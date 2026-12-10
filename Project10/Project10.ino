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
// ライブラリ：ESP32-A2DP（libraries/ESP32-A2DP）。I2S はボードパッケージの ESP_I2S を使う。

#include <ESP_I2S.h>
#include <BluetoothA2DPSink.h>
#include <driver/gpio.h>
#include <esp_bt_main.h>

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

// ライブラリの音量調整を差し替える：本体が音量をかけている間は、受信した音声を変えない
class SwitchableVolumeControl : public A2DPDefaultVolumeControl {
 public:
  void update_audio_data(Frame* data, uint16_t frameCount) override {
    if (!playerAppliesVolume && phoneAbsVolume) A2DPDefaultVolumeControl::update_audio_data(data, frameCount);
  }
};

SwitchableVolumeControl volumeControl;
I2SClass i2s;
BluetoothA2DPSink a2dpSink(i2s);

// 接続状態が変わったとき
void onConnectionState(esp_a2d_connection_state_t state, void*) {
  Serial.printf("Connection: %s\n", a2dpSink.to_str(state));
  phoneConnected = state == ESP_A2D_CONNECTION_STATE_CONNECTED;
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

// 本体から受信した1行を処理する。形式の合わない行は無視する
void handlePlayerLine(const char* line, unsigned long& playerMs, bool& playerHeard) {
  int volume, end = -1;
  if (!strcmp(line, "BT")) {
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

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("=== Bluetooth A2DP receiver ===");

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
  Serial.printf("Waiting for connection: %s\n", BT_NAME);
}

void loop() {
  pollPlayer();
  delay(10);
}
