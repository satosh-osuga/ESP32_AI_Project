// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Bluetooth 受信係（初代 ESP32-WROOM-32）。
// スマートフォンの音を Bluetooth（A2DP シンク）で受け、I2S マスターとして本体（Project9、ESP32-S3）へ送る。
// I2S は 16bit・ステレオ、Philips 形式。本体側（Project9/BtInput.h）と合わせること。
// 音量は、UART で本体とやり取りしてスマートフォンと連動させる（形式は Project9/BtVolume.h）。
// 本体が Bluetooth 入力モードの間は、ここでは音声を減衰せず、本体だけで音量をかける。
// 本体とつながっていなければ、これまでどおりここでスマートフォンの音量をかける。
// 本体から曲送りの指示を受けたら、スマートフォンを前の曲/次の曲にする（AVRCP）。
// 起動したら、前回の接続先に、つながるまで何回か接続し直す。
// 本体がスリープする通知を受けたら、スマートフォンを切断して再起動し、Bluetooth を起動せずにライトスリープで待つ。
// 本体からの "WAKE" を受信したら、もう一度再起動して通常の動作に戻る（起動時の再接続でスマートフォンにつながる）。
// ライブラリ：ESP32-A2DP（libraries/ESP32-A2DP）。I2S はボードパッケージの ESP_I2S を使う。

#include <ESP_I2S.h>
#include <BluetoothA2DPSink.h>
#include <driver/gpio.h>
#include <esp_bt_main.h>
#include <esp_sleep.h>
#include <esp_system.h>

// Classic BT を使う宣言。コア 4.0.0 は、これが無いと起動時に BT 用のメモリを解放し、Bluetooth が起動できない
// （ESP32-A2DP は旧名のヘッダーを探すため、ここで読み込む）
#if __has_include("esp32-hal-alloc-bt-classic-mem.h")
#include "esp32-hal-alloc-bt-classic-mem.h"
#endif

const char* BT_NAME = "ESP32-Player";  // スマートフォンに表示される名前

const int I2S_BCLK_PIN = 26;  // → 本体の GPIO15
const int I2S_LRCK_PIN = 25;  // → 本体の GPIO16
const int I2S_DOUT_PIN = 22;  // → 本体の GPIO44

const int UART_TX_PIN = 17;  // → 本体の GPIO3
const int UART_RX_PIN = 16;  // ← 本体の GPIO43

const uint32_t PLAYER_TIMEOUT_MS = 3500;  // この時間 "BT" が来なければ、本体は音量をかけていない
const uint32_t STATUS_INTERVAL_MS = 1000; // 状態を本体に送る間隔

const int BOOT_RECONNECT_TRIES = 10;              // 起動時に、前回の接続先へ接続を試みる回数
const uint32_t BOOT_RECONNECT_FIRST_MS = 3000;    // A2DP の準備ができてから、最初に試みるまで
const uint32_t BOOT_RECONNECT_INTERVAL_MS = 7000; // 失敗（または無応答）から、次に試みるまで

const uint32_t DISCONNECT_WAIT_MS = 2000;  // 待機に入る前に、スマートフォンの切断を待つ最長の時間
const uint32_t WAKE_LISTEN_MS = 2500;      // 待機中に起きたら、この時間 "WAKE" を待つ（本体は1秒ごとに送る）
const uint64_t LINE_LOW_CHECK_US = 1000000; // 受信の線が LOW のままのときに、調べ直す間隔
const uint32_t STANDBY_MAGIC = 0x534C4550;  // 再起動後に待機することを表す値

static RTC_NOINIT_ATTR uint32_t standbyMagic;  // 再起動をまたいで残る（電源を入れた直後は不定）

static volatile bool playerAppliesVolume = false;  // 本体が音量をかけている（ここでは減衰しない）
static volatile bool phoneAbsVolume = false;       // スマートフォンから音量の指定があった（絶対音量に対応）
static volatile bool phoneConnected = false;
static volatile int phoneVolume = -1;              // スマートフォンの音量（0-127、不明は -1）
static volatile bool statusChanged = false;        // 接続状態が変わったので、すぐに送る
static volatile bool phoneVolumeChanged = false;   // スマートフォンで音量が変えられたので、本体に送る
static volatile bool notifyReady = false;          // スマートフォンが、音量の通知を受け付けている
static volatile bool notifyStarted = false;        // この接続で、通知の登録があった
static volatile bool registeredEvent = false;      // 最初の登録があったので、本体に知らせる
static volatile int resendVolume = -1;             // 通知を受け付けていない間に指定された音量（登録されたら送り直す）
static volatile bool bootReconnect = true;         // 起動時の再接続中（一度つながるか、回数を使い切ると終わり）
static volatile bool a2dpReady = false;            // A2DP の準備ができた（これより前の接続要求は失われる）
static volatile uint32_t linkEventMs = 0;          // 最後に接続状態が変わった（または接続を要求した）時刻

// ライブラリの音量調整を差し替える：本体が音量をかけている間は、受信した音声を変えない
class SwitchableVolumeControl : public A2DPDefaultVolumeControl {
 public:
  void update_audio_data(Frame* data, uint16_t frameCount) override {
    if (!playerAppliesVolume && phoneAbsVolume) A2DPDefaultVolumeControl::update_audio_data(data, frameCount);
  }
};

// ライブラリは、A2DP の初期化（非同期）が終わる前に前回の接続先へ接続を要求するため、その要求は失われる。
// 起動時の再接続の間はライブラリからの再接続を止めて、準備ができてから loop で要求する
class ReconnectingSink : public BluetoothA2DPSink {
 public:
  using BluetoothA2DPSink::BluetoothA2DPSink;

  // ライブラリが呼ぶ再接続。起動時の再接続が終わったあとは、これまでどおり（通信が途切れたときの再接続）
  bool reconnect() override { return bootReconnect ? false : BluetoothA2DPSink::reconnect(); }

  bool requestReconnect() { return BluetoothA2DPSink::reconnect(); }
  bool hasLastDevice() { return has_last_connection(); }

 protected:
  void av_hdl_a2d_evt(uint16_t event, void* param) override {
    BluetoothA2DPSink::av_hdl_a2d_evt(event, param);
    if (event == ESP_A2D_PROF_STATE_EVT &&
        static_cast<esp_a2d_cb_param_t*>(param)->a2d_prof_stat.init_state == ESP_A2D_INIT_SUCCESS) {
      linkEventMs = millis();
      a2dpReady = true;
    }
  }
};

SwitchableVolumeControl volumeControl;
I2SClass i2s;
ReconnectingSink a2dpSink(i2s);

// 接続状態が変わったとき
void onConnectionState(esp_a2d_connection_state_t state, void*) {
  Serial.printf("Connection: %s\n", a2dpSink.to_str(state));
  linkEventMs = millis();
  phoneConnected = state == ESP_A2D_CONNECTION_STATE_CONNECTED;
  if (phoneConnected && bootReconnect) {
    bootReconnect = false;
    Serial.println("Reconnect: finished (connected)");
  }
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    phoneVolume = -1;
    notifyReady = false;
    notifyStarted = false;
    resendVolume = -1;
  }
  statusChanged = true;
}

// 再生の状態が変わったとき
void onAudioState(esp_a2d_audio_state_t state, void*) {
  static int lastState = -1;
  if (state == lastState) return;  // 同じ状態が続けて通知されることがある
  lastState = state;
  Serial.printf("Audio: %s\n", a2dpSink.to_str(state));
}

// サンプリング周波数が決まったとき（44.1kHz または 48kHz など）：I2S の出力を合わせる
void onSampleRate(uint16_t rate) {
  Serial.printf("Sample rate: %u Hz\n", (unsigned)rate);
  if (!i2s.configureTX(rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("I2S reconfiguration failed");
  }
}

// スマートフォンで音量が変えられたとき（Bluetooth のタスクから呼ばれるので、送信は loop で行う）
void onPhoneVolume(int volume) {
  Serial.printf("Phone volume: %d\n", volume);
  phoneAbsVolume = true;
  phoneVolume = volume;
  resendVolume = -1;
  phoneVolumeChanged = true;
}

// スマートフォンが音量の通知を登録したとき（通知を1回送るたびに、登録し直してくる）
void onVolumeNotifyRegistered(int) {
  notifyReady = true;
  if (!notifyStarted) {
    notifyStarted = true;
    registeredEvent = true;
  }
}

// 本体の音量をスマートフォンに知らせる
void sendVolumeToPhone(int volume) {
  const bool ready = notifyReady;
  notifyReady = false;
  resendVolume = ready ? -1 : volume;
  if (phoneVolume >= 0) phoneVolume = volume;
  a2dpSink.set_volume(volume);
}

// 本体がスリープする：スマートフォンを切断して再起動し、待機する（戻らない）。
// ライブラリの end() は前回の接続先を消すので使わず、再起動で Bluetooth を止める
void sleepWithPlayer() {
  Serial.println("Player: sleep");
  bootReconnect = true;  // ライブラリからの再接続を止める
  if (a2dpSink.get_connection_state() != ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    a2dpSink.disconnect();
    const uint32_t startMs = millis();
    while (a2dpSink.get_connection_state() != ESP_A2D_CONNECTION_STATE_DISCONNECTED &&
           millis() - startMs < DISCONNECT_WAIT_MS) {
      delay(20);
    }
    delay(200);  // 切断の通信が終わるのを待つ
  }
  standbyMagic = STANDBY_MAGIC;
  Serial.flush();
  esp_restart();
}

// 待機中：本体の "WAKE" を timeoutMs まで待つ。受信したら true。ほかの行やノイズは無視する
bool waitForWake(uint32_t timeoutMs) {
  char line[8];
  size_t len = 0;
  const uint32_t startMs = millis();
  while (millis() - startMs < timeoutMs) {
    while (Serial2.available() > 0) {
      const int ch = Serial2.read();
      if (ch == '\n') {
        line[len < sizeof(line) ? len : 0] = '\0';
        if (!strcmp(line, "WAKE")) return true;
        len = 0;
      } else if (ch != '\r') {
        if (len < sizeof(line) - 1) line[len++] = (char)ch;
        else len = sizeof(line);  // 長すぎる行は、改行まで捨てる
      }
    }
    delay(10);
  }
  return false;
}

// 受信の線が動くまでライトスリープする（GPIO16 は RTC GPIO ではないので、ディープスリープからは起こせない）
void sleepUntilReceive() {
  const gpio_num_t rx = (gpio_num_t)UART_RX_PIN;
  Serial.flush();
  while (true) {
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    if (gpio_get_level(rx)) {  // 受信の始まり（LOW）で起きる
      gpio_wakeup_enable(rx, GPIO_INTR_LOW_LEVEL);
      esp_sleep_enable_gpio_wakeup();
      esp_light_sleep_start();
      gpio_wakeup_disable(rx);
      return;
    }
    // LOW のまま（本体の電源が切れているなど）では、すぐに起きてしまうので、時間で起きて調べる
    esp_sleep_enable_timer_wakeup(LINE_LOW_CHECK_US);
    esp_light_sleep_start();
    if (gpio_get_level(rx)) return;
  }
}

// 本体がスリープしている間の待機。Bluetooth は起動しない。"WAKE" を受信したら再起動する（戻らない）
void standbyUntilWake() {
  Serial2.begin(115200, SERIAL_8N1, UART_RX_PIN, -1);  // 送信はしない
  gpio_set_pull_mode((gpio_num_t)UART_RX_PIN, GPIO_PULLUP_ONLY);
  gpio_sleep_sel_dis((gpio_num_t)UART_RX_PIN);  // ライトスリープ中も、プルアップを効かせたままにする
  Serial.println("Standby: waiting for player");
  while (!waitForWake(WAKE_LISTEN_MS)) sleepUntilReceive();
  Serial.println("Standby: wake, restarting");
  Serial.flush();
  esp_restart();
}

// 本体から受信した1行を処理する。形式の合わない行は無視する
void handlePlayerLine(const char* line, unsigned long& playerMs, bool& playerHeard) {
  int volume, end = -1;
  if (!strcmp(line, "SLEEP")) {
    sleepWithPlayer();
  } else if (!strcmp(line, "BT")) {
    playerHeard = true;
    playerMs = millis();
  } else if (!strcmp(line, "NEXT") || !strcmp(line, "PREV")) {
    if (!phoneConnected) return;
    const bool next = line[0] == 'N';
    Serial.println(next ? "Player: next track" : "Player: previous track");
    if (next) a2dpSink.next();  // ボタンを押して離すまで、約 0.1 秒かかる
    else a2dpSink.previous();
  } else if (sscanf(line, "VOL %d%n", &volume, &end) == 1 && end >= 0 && !line[end] && volume >= 0 && volume <= 127) {
    if (!phoneConnected) return;
    Serial.printf("Player volume: %d\n", volume);
    sendVolumeToPhone(volume);
  }
}

// 本体との通信（待たない）
void pollPlayer() {
  static char line[24];
  static size_t len = 0;
  static bool overflow = false;  // 長すぎる行は、改行まで捨てる（本体の起動時のメッセージなど）
  static unsigned long playerMs = 0;
  static bool playerHeard = false;
  static unsigned long statusMs = 0;

  for (int n = Serial2.available(); n > 0; n--) {
    const int ch = Serial2.read();
    if (ch == '\n') {
      line[len] = '\0';
      if (!overflow && len) handlePlayerLine(line, playerMs, playerHeard);
      len = 0;
      overflow = false;
    } else if (ch != '\r') {
      if (len < sizeof(line) - 1) line[len++] = (char)ch;
      else overflow = true;
    }
  }

  if (playerHeard && millis() - playerMs >= PLAYER_TIMEOUT_MS) playerHeard = false;
  if (playerHeard != playerAppliesVolume) {
    playerAppliesVolume = playerHeard;
    Serial.println(playerHeard ? "Volume: applied by player" : "Volume: applied here");
  }

  // 状態を先に送る（本体は、接続を知ってから音量を受け付ける）
  if (statusChanged || millis() - statusMs >= STATUS_INTERVAL_MS) {
    statusChanged = false;
    statusMs = millis();
    Serial2.printf("LINK %d %d\n", phoneConnected ? 1 : 0, (int)phoneVolume);
  }
  if (registeredEvent) {
    registeredEvent = false;
    Serial2.print("REG\n");
  }
  if (phoneVolumeChanged) {
    phoneVolumeChanged = false;
    const int volume = phoneVolume;
    if (volume >= 0) Serial2.printf("VOL %d\n", volume);
  }
  const int resend = resendVolume;
  if (resend >= 0 && notifyReady) sendVolumeToPhone(resend);
}

// 起動時の再接続（待たない）。接続中や、スマートフォンから接続してきている間は要求しない
void pollBootReconnect() {
  static int tries = 0;
  if (!bootReconnect || !a2dpReady) return;
  if (a2dpSink.get_connection_state() != ESP_A2D_CONNECTION_STATE_DISCONNECTED) return;
  const uint32_t since = linkEventMs;
  if (millis() - since < (tries ? BOOT_RECONNECT_INTERVAL_MS : BOOT_RECONNECT_FIRST_MS)) return;

  if (tries >= BOOT_RECONNECT_TRIES) {
    bootReconnect = false;
    Serial.println("Reconnect: gave up");
    return;
  }
  tries++;
  linkEventMs = millis();
  Serial.printf("Reconnect: try %d/%d\n", tries, BOOT_RECONNECT_TRIES);
  if (!a2dpSink.requestReconnect()) Serial.println("Reconnect: request failed");
}

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("=== Bluetooth A2DP receiver ===");

  // 本体のスリープで再起動したときは、待機する。電源を入れたときやリセットしたときは、通常どおり起動する
  const bool standby = esp_reset_reason() == ESP_RST_SW && standbyMagic == STANDBY_MAGIC;
  standbyMagic = 0;
  if (standby) standbyUntilWake();

  Serial2.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);
  gpio_set_pull_mode((gpio_num_t)UART_RX_PIN, GPIO_PULLUP_ONLY);  // 未配線のときに、ノイズを拾わないようにする

  // 音声が無い間も、クロックと無音を出し続ける
  i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
  if (!i2s.begin(I2S_MODE_STD, 44100, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S initialization failed");
    while (true) delay(1000);
  }

  a2dpSink.set_on_connection_state_changed(onConnectionState);
  a2dpSink.set_on_audio_state_changed(onAudioState);
  a2dpSink.set_sample_rate_callback(onSampleRate);
  a2dpSink.set_volume_control(&volumeControl);
  a2dpSink.set_avrc_rn_volumechange(onPhoneVolume);
  a2dpSink.set_avrc_rn_volumechange_completed(onVolumeNotifyRegistered);
  a2dpSink.start(BT_NAME, true);  // 電源を入れ直したときは、前の相手に接続し直す
  if (esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED) {
    Serial.println("Bluetooth start failed");
    while (true) delay(1000);
  }
  const bool hasLast = a2dpSink.hasLastDevice();
  if (!hasLast) bootReconnect = false;
  Serial.printf("Last device: %s\n", hasLast ? "saved" : "none");
  Serial.printf("Waiting for connection: %s\n", BT_NAME);
}

void loop() {
  pollBootReconnect();
  pollPlayer();
  delay(10);
}
