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
// スマートフォンで再生中の曲名とアーティスト名（AVRCP）を、本体に送る（切断されたら、消すように送る）。
// 起動したら、前回の接続先に、つながるまで何回か接続し直す。
// 本体が Bluetooth 入力モードを抜けたら（"IDLE"）、HOLD_MS の間はスマートフォンとの接続を維持する。
// 再生中だったら一時停止を指示し、その間に本体がモードに戻れば（"WAKE"）、再生を指示する（AVRCP）。
// 維持している間にスマートフォン側で再生が操作されたら、再生の指示はしない。
// 次のときは待機する：スマートフォンを切断して再起動し、Bluetooth を起動せずにライトスリープで待つ。
//   ・維持の時間が過ぎた
//   ・本体がスリープする（"SLEEP"。すぐに待機する）
//   ・モードを抜けた時点や維持している間に、スマートフォンが接続していない
// 待機中に本体からの "WAKE"（本体が Bluetooth 入力モードの間）を受信したら、もう一度再起動して通常の動作に戻る
// （起動時の再接続でスマートフォンにつながる）。
// 再生中（または、こちらが一時停止させたまま）で待機した場合は、復帰して接続した後、スマートフォンに再生を指示する。
// 起きている間に、本体からのコマンドが PLAYER_SILENCE_MS（3分）届かなければ、待機する（本体の電源が急に切れた場合など。
// 起動してから一度も届かない場合も同じ）。本体は、動いていれば約1秒ごとに何か送る（Bluetooth 入力モード中は
// "WAKE"、モード外では、こちらが送る "LINK" への返事の "IDLE"）。形式の合わない行は数えない。
// 起きている間は、各コアの CPU の負荷を約1秒ごとに本体へ送る（"CPU"。本体が診断に表示する）。
// 本体からの存在確認（"PING"）には、起きているときも待機中も "PONG" を返す（待機中は、返事をして待機を続ける）。
// このプログラムは、本体から UART で更新できる（FwUpdate.h）。更新するプログラムを変えたら、FW_VERSION を上げる。
// 更新した直後の最初の起動（確定前）は、待機の起動でも、通常どおり I2S と Bluetooth を起動して自己診断し、
// Bluetooth が動き出したら確定して、待機に入る（スマートフォンへは接続せず、前回の接続先も変えない）。
// 起動に失敗したら前のプログラムに戻す。止まったときは、20秒で再起動して戻る。
// 状態表示の LED：ゆっくり明るくなって消える（くり返し）のはスマートフォンが接続中、点滅はファームウェアの更新中、
// 消灯はそれ以外（接続待ち、待機中）。
// 起動状態の LED：起きている間は点灯、待機中は消灯（待機中に本体からの受信などで短時間起きても、点灯しない）。
// ファームウェアの更新中は点灯する。
// ライブラリ：ESP32-A2DP（libraries/ESP32-A2DP）。I2S はボードパッケージの ESP_I2S を使う。

#include <ESP_I2S.h>
#include <BluetoothA2DPSink.h>
#include <Ticker.h>
#include <driver/gpio.h>
#include <esp_bt_main.h>
#include <esp_sleep.h>
#include <esp_system.h>

// Classic BT を使う宣言。コア 4.0.0 は、これが無いと起動時に BT 用のメモリを解放し、Bluetooth が起動できない
// （ESP32-A2DP は旧名のヘッダーを探すため、ここで読み込む）
#if __has_include("esp32-hal-alloc-bt-classic-mem.h")
#include "esp32-hal-alloc-bt-classic-mem.h"
#endif

// ファームのバージョン。3桁の整数で、100 が 1.00。本体に置くファイルの名前は esp32fw_<この番号>.bin
#define FW_VERSION 109

const char* BT_NAME = "StellaOne-Player";  // スマートフォンに表示される名前

const int I2S_BCLK_PIN = 26;  // → 本体の GPIO15
const int I2S_LRCK_PIN = 25;  // → 本体の GPIO16
const int I2S_DOUT_PIN = 22;  // → 本体の GPIO44

const int UART_TX_PIN = 17;  // → 本体の GPIO3
const int UART_RX_PIN = 16;  // ← 本体の GPIO43

const int LED_PIN = 33;  // 状態表示の外付け LED（GPIO33 → 抵抗 → LED → GND。HIGH で点灯）
const int POWER_LED_PIN = 32;  // 起動状態の外付け LED（GPIO32。HIGH で点灯）
const int LED_BRIGHTNESS_PERCENT = 25;  // 点灯の明るさ（PWM のデューティ、%）。2つの LED で共通
const uint32_t LED_PWM_HZ = 5000;       // ちらつきが見えない周波数
const uint8_t LED_PWM_BITS = 12;        // 暗いところの変化も滑らかに見える分解能
const uint32_t LED_DUTY_ON = ((1 << LED_PWM_BITS) - 1) * LED_BRIGHTNESS_PERCENT / 100;  // 点灯（最大）のデューティ
const uint32_t LED_BREATH_PERIOD_MS = 3000;  // 接続中の LED が、消灯から最大になって消灯に戻るまでの時間
const uint32_t LED_BREATH_STEP_MS = 20;      // 明るさを変える間隔
const float LED_GAMMA = 2.2f;                // 目には明るさが一定の調子で変わるように見せる補正

const uint32_t PLAYER_TIMEOUT_MS = 3500;  // この時間 "BT" が来なければ、本体は音量をかけていない
const uint32_t PLAYER_SILENCE_MS = 3 * 60 * 1000;  // この時間、本体からコマンドが届かなければ、待機する
const uint32_t STATUS_INTERVAL_MS = 1000; // 状態を本体に送る間隔
const uint32_t CPU_INTERVAL_MS = 1000;    // CPU の負荷を測って、本体に送る間隔

const size_t META_TITLE_MAX = 120;      // 本体に送る曲名の最大バイト数（本体の BT_TITLE_MAX と合わせる）
const size_t META_ARTIST_MAX = 80;      // 同じく、アーティスト名（本体の BT_ARTIST_MAX）
const uint32_t META_SETTLE_MS = 300;    // 曲名とアーティスト名は別々に届くので、この時間続きが無ければそろったとみなす
const uint32_t META_RESEND_MS = 5000;   // 曲の情報を本体に送り直す間隔（本体の起動や取りこぼしに備える）

const int BOOT_RECONNECT_TRIES = 13;              // 起動時に、前回の接続先へ接続を試みる回数
const uint32_t BOOT_RECONNECT_FIRST_MS = 500;     // A2DP の準備ができてから、最初に試みるまで
const int BOOT_RECONNECT_QUICK_RETRIES = 3;       // 最初の何回かは、短い間隔で試み直す（最初が早すぎた場合の保険）
const uint32_t BOOT_RECONNECT_QUICK_MS = 1500;    // 失敗（または無応答）から、次に試みるまで（短い間隔）
const uint32_t BOOT_RECONNECT_INTERVAL_MS = 7000; // 同上（それ以降）

const uint32_t HOLD_MS = 3 * 60 * 1000;     // 本体がモードを抜けてから、接続を維持する時間
const uint32_t HOLD_SETTLE_MS = 3000;       // 一時停止を指示してから、再生状態の通知を信用するまで
const int HOLD_PAUSE_TRIES = 3;             // 一時停止しないときに、指示する最大の回数

const uint32_t DISCONNECT_WAIT_MS = 2000;  // 待機に入る前に、スマートフォンの切断を待つ最長の時間
const uint32_t WAKE_LISTEN_MS = 2500;      // 待機中に起きたら、この時間 "WAKE" と "PING" を待つ（本体は1秒以内の間隔で送る）
const uint64_t LINE_LOW_CHECK_US = 1000000; // 受信の線が LOW のままのときに、調べ直す間隔
const uint32_t STANDBY_MAGIC = 0x534C4550;  // 再起動後に待機することを表す値
const uint32_t RESUME_MAGIC = 0x504C4159;   // 復帰したら再生を再開することを表す値

const uint32_t RESUME_AVRC_WAIT_MS = 15000; // 接続してから、AVRCP の準備を待つ最長の時間
const uint32_t RESUME_FIRST_MS = 500;       // AVRCP の準備ができてから、最初に再生を指示するまで
const uint32_t RESUME_RETRY_MS = 1500;      // 再生が始まらないときに、指示し直すまで
const int RESUME_TRIES = 5;                 // 再生を指示する最大の回数（PLAY は再生中に届いても何も変わらない）

// 起動からの経過 ms を付けて、ログを1行出す（復帰にかかる時間を測るため）
#define LOGT(fmt, ...) Serial.printf("[%6lu ms] " fmt "\n", (unsigned long)millis(), ##__VA_ARGS__)

static RTC_NOINIT_ATTR uint32_t standbyMagic;  // 再起動をまたいで残る（電源を入れた直後は不定）
static RTC_NOINIT_ATTR uint32_t resumeMagic;   // 同上。復帰したら再生を再開する

// LED を PWM につなぐ（消灯の状態になる）。起きて動くときだけ呼ぶ。待機中は PWM につながず、普通の出力の LOW に
// しておく（ライトスリープ中は PWM のクロックが止まるので、確実に消しておくため）
void ledsBegin() {
  ledcAttach(LED_PIN, LED_PWM_HZ, LED_PWM_BITS);
  ledcAttach(POWER_LED_PIN, LED_PWM_HZ, LED_PWM_BITS);
}

// LED を点灯（LED_BRIGHTNESS_PERCENT の明るさ）または消灯する。ledsBegin の後で使う
void ledSet(int pin, bool on) {
  ledcWrite(pin, on ? LED_DUTY_ON : 0);
}

static Ticker ledBreathTicker;  // 接続中の LED の明るさを変えるタイマー。通常の動作でだけ動かす（ledBreathStep）

// 再起動して、待機する（戻らない）
void restartToStandby() {
  standbyMagic = STANDBY_MAGIC;
  ledBreathTicker.detach();
  ledSet(LED_PIN, false);
  ledSet(POWER_LED_PIN, false);
  Serial.flush();
  esp_restart();
}

#include "FwUpdate.h"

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
static volatile bool avrcReady = false;            // AVRCP の準備ができた（再生などの指示を送れる）
static volatile int playStatus = -1;               // スマートフォンから通知された再生状態（AVRCP、不明は -1）
static volatile bool audioStarted = false;         // 音声のストリームが流れている（A2DP）
static bool resumePlay = false;                    // 再生の再開中（待機からの復帰、または維持中にモードに戻った）
static bool resumeWasConnected = false;            // 再開中：接続を確認した
static bool resumeWasReady = false;                // 再開中：AVRCP の準備を確認した
static uint32_t resumeStepMs = 0;
static int resumeTries = 0;                        // 再生を指示した回数
static uint32_t resumeFirstMs = RESUME_FIRST_MS;   // 最初に再生を指示するまでの時間
static bool resumeForce = false;                   // 再生状態の通知が古いかもしれないので、最初の指示は状態を見ずに送る
static uint32_t playerLineMs = 0;                  // 本体からコマンドが最後に届いた時刻（起動直後は、起動した時刻）
static bool holding = false;                       // 本体がモードを抜けて、接続を維持している
static uint32_t holdStartMs = 0;
static bool holdResume = false;                    // モードに戻ったら、再生を再開する
static bool holdPauseSeen = false;                 // 一時停止したことを確認した
static uint32_t holdPauseMs = 0;                   // 最後に一時停止を指示した時刻
static int holdPauseTries = 0;                     // 一時停止を指示した回数

// 曲の情報。Bluetooth のタスクと loop の両方が使うので、metaMux で排他する
struct TrackInfo {
  char title[META_TITLE_MAX + 1];
  char artist[META_ARTIST_MAX + 1];
};
static portMUX_TYPE metaMux = portMUX_INITIALIZER_UNLOCKED;
static TrackInfo metaIncoming = {};      // スマートフォンから受け取っている途中の内容
static TrackInfo metaCurrent = {};       // 本体に送る内容
static bool metaPending = false;         // metaIncoming に、まだ反映していない内容がある
static uint32_t metaPendingMs = 0;       // 最後に受け取った時刻
static volatile bool metaChanged = false;  // metaCurrent が変わったので、すぐに送る

// 状態表示の LED：接続中は、ゆっくり明るくなって消えるのをくり返す（タイマーから LED_BREATH_STEP_MS ごとに呼ぶ）。
// この LED を書くのはここだけにして、接続状態の通知（別のタスク）とは競合しないようにする
static void ledBreathStep() {
  static bool breathing = false;
  static uint32_t startMs = 0;
  if (!phoneConnected) {
    if (breathing) ledSet(LED_PIN, false);
    breathing = false;
    return;
  }
  if (!breathing) {  // 接続した直後は、消灯から始める
    breathing = true;
    startMs = millis();
  }
  const float phase = (float)((millis() - startMs) % LED_BREATH_PERIOD_MS) / LED_BREATH_PERIOD_MS;
  const float level = 0.5f - 0.5f * cosf(2.0f * PI * phase);  // 0 → 1 → 0
  ledcWrite(LED_PIN, (uint32_t)(powf(level, LED_GAMMA) * LED_DUTY_ON + 0.5f));
}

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
      LOGT("A2DP: ready");
    }
  }
};

SwitchableVolumeControl volumeControl;
I2SClass i2s;
ReconnectingSink a2dpSink(i2s);

// 曲の情報の文字列を、dst（size バイト）に写す。制御文字、UTF-8 として不正なバイト、前後の空白を除き、
// 入りきらない分は、文字の区切りで切り捨てる
void copyMetaText(char* dst, size_t size, const uint8_t* src) {
  size_t len = 0;
  while (src && *src) {
    const uint8_t c = *src;
    const int n = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c >= 0xF0 && c <= 0xF4) ? 4 : 0;
    int i = 1;
    while (i < n && (src[i] & 0xC0) == 0x80) i++;
    if (!n || i < n) {  // 不正なバイト
      src++;
      continue;
    }
    const bool control = c < 0x20 || c == 0x7F || (c == 0xC2 && src[1] < 0xA0);
    if (!control && !(c == ' ' && !len)) {
      if (len + n >= size) break;
      memcpy(dst + len, src, n);
      len += n;
    }
    src += n;
  }
  while (len && dst[len - 1] == ' ') len--;
  dst[len] = '\0';
}

// 曲の情報を1項目受け取ったとき（Bluetooth のタスクから呼ばれる）
void onMetadata(uint8_t id, const uint8_t* text) {
  if (id != ESP_AVRC_MD_ATTR_TITLE && id != ESP_AVRC_MD_ATTR_ARTIST) return;
  const bool title = id == ESP_AVRC_MD_ATTR_TITLE;
  char value[META_TITLE_MAX + 1];
  copyMetaText(value, title ? META_TITLE_MAX + 1 : META_ARTIST_MAX + 1, text);
  portENTER_CRITICAL(&metaMux);
  if (title) strlcpy(metaIncoming.title, value, sizeof(metaIncoming.title));
  else strlcpy(metaIncoming.artist, value, sizeof(metaIncoming.artist));
  metaPending = true;
  metaPendingMs = millis();
  portEXIT_CRITICAL(&metaMux);
}

// 曲が変わったとき（このあと、新しい曲の情報が届く）：前の曲の項目が残らないようにする
void onTrackChange(uint8_t*) {
  portENTER_CRITICAL(&metaMux);
  metaIncoming = {};
  metaPending = false;
  portEXIT_CRITICAL(&metaMux);
}

// 曲の情報を消す
void clearTrackInfo() {
  portENTER_CRITICAL(&metaMux);
  metaIncoming = {};
  metaCurrent = {};
  metaPending = false;
  portEXIT_CRITICAL(&metaMux);
  metaChanged = true;
}

// 曲の情報を本体に送る（待たない）。本体が Bluetooth 入力モードの間（"BT" が届いている間）に、
// 内容が変わったとき、"BT" が届き始めたとき、一定の間隔で送る
void pollTrackInfo(bool playerHeard) {
  static bool wasHeard = false;
  static uint32_t sentMs = 0;
  TrackInfo info;
  bool updated = false;
  portENTER_CRITICAL(&metaMux);
  if (metaPending && millis() - metaPendingMs >= META_SETTLE_MS) {
    metaPending = false;
    updated = strcmp(metaCurrent.title, metaIncoming.title) || strcmp(metaCurrent.artist, metaIncoming.artist);
    metaCurrent = metaIncoming;
  }
  info = metaCurrent;
  portEXIT_CRITICAL(&metaMux);
  if (updated) {
    metaChanged = true;
    LOGT("Track: %s / %s", info.title, info.artist);
  }

  const bool started = playerHeard && !wasHeard;
  wasHeard = playerHeard;
  if (!playerHeard) return;
  if (!started && !metaChanged && millis() - sentMs < META_RESEND_MS) return;
  metaChanged = false;
  sentMs = millis();
  Serial2.printf("META %s\t%s\n", info.title, info.artist);
}

// 接続状態が変わったとき
void onConnectionState(esp_a2d_connection_state_t state, void*) {
  LOGT("Connection: %s", a2dpSink.to_str(state));
  linkEventMs = millis();
  phoneConnected = state == ESP_A2D_CONNECTION_STATE_CONNECTED;  // LED は ledBreathStep がこれを見て変える
  if (phoneConnected && bootReconnect) {
    bootReconnect = false;
    Serial.println("Reconnect: finished (connected)");
  }
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    phoneVolume = -1;
    notifyReady = false;
    notifyStarted = false;
    resendVolume = -1;
    playStatus = -1;
    audioStarted = false;
    clearTrackInfo();
  }
  statusChanged = true;
}

// 再生の状態が変わったとき
void onAudioState(esp_a2d_audio_state_t state, void*) {
  static int lastState = -1;
  audioStarted = state == ESP_A2D_AUDIO_STATE_STARTED;
  if (state == lastState) return;  // 同じ状態が続けて通知されることがある
  lastState = state;
  LOGT("Audio: %s", a2dpSink.to_str(state));
}

// AVRCP の準備ができた、または切れたとき
void onAvrcState(bool connected) {
  avrcReady = connected;
  LOGT("AVRCP: %s", connected ? "ready" : "disconnected");
  if (!connected) playStatus = -1;
}

// スマートフォンの再生状態が通知されたとき
void onPlayStatus(esp_avrc_playback_stat_t status) {
  playStatus = status;
  LOGT("Play status: %d", (int)status);  // 0:停止 1:再生中 2:一時停止 3:早送り 4:巻き戻し
}

// スマートフォンが再生中か。iOS は一時停止してもしばらく音声のストリームを流したままにするので、
// AVRCP の再生状態を優先する。接続してから一度も通知が無ければ、ストリームの状態で判断する
bool isPhonePlaying() {
  if (!phoneConnected) return false;
  const int status = playStatus;
  if (status < 0) return audioStarted;
  return status == ESP_AVRC_PLAYBACK_PLAYING || status == ESP_AVRC_PLAYBACK_FWD_SEEK ||
         status == ESP_AVRC_PLAYBACK_REV_SEEK;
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

// スマートフォンとつながっていれば、切断して、終わるのを待つ
void disconnectPhone() {
  if (a2dpSink.get_connection_state() == ESP_A2D_CONNECTION_STATE_DISCONNECTED) return;
  a2dpSink.disconnect();
  const uint32_t startMs = millis();
  while (a2dpSink.get_connection_state() != ESP_A2D_CONNECTION_STATE_DISCONNECTED &&
         millis() - startMs < DISCONNECT_WAIT_MS) {
    delay(20);
  }
  delay(200);  // 切断の通信が終わるのを待つ
}

// 待機する：スマートフォンを切断して再起動し、待機する（戻らない）。
// ライブラリの end() は前回の接続先を消すので使わず、再起動で Bluetooth を止める
void enterStandby() {
  const bool playing = isPhonePlaying();  // 切断すると iOS は一時停止するので、先に調べる
  // 前の再開がまだ終わっていないとき（接続する前にまた待機する場合）と、
  // 維持するために一時停止させたままのときは、次の復帰に持ち越す
  const bool resume = playing || resumePlay || (holding && holdResume);
  resumeMagic = resume ? RESUME_MAGIC : 0;
  LOGT("Standby: enter (%s)", playing ? "playing" : resume ? "resume pending" : "not playing");
  bootReconnect = true;  // ライブラリからの再接続を止める
  disconnectPhone();
  restartToStandby();
}

// 本体の存在確認に返事をする（先頭の改行は、待機中の線の乱れと区切るため）
void sendPong() {
  Serial2.print("\nPONG\n");
}

// 待機中：本体の "WAKE" を timeoutMs まで待つ。受信したら true。"PING" と "FW CHECK" には返事をして、待ち続ける。
// "FW BEGIN" なら、ファームを更新する（再起動するので、戻らない）。ほかの行やノイズは無視する
bool waitForWake(uint32_t timeoutMs) {
  char line[FW_LINE_SIZE];
  size_t len = 0;
  bool ponged = false;  // ログは1回だけ出す
  const uint32_t startMs = millis();
  while (millis() - startMs < timeoutMs) {
    while (Serial2.available() > 0) {
      const int ch = Serial2.read();
      if (ch == '\n') {
        line[len < sizeof(line) ? len : 0] = '\0';
        if (!strcmp(line, "WAKE")) return true;
        if (!strcmp(line, "PING")) {
          sendPong();
          if (!ponged) LOGT("Standby: pong");
          ponged = true;
        }
        if (!strncmp(line, "FW CHECK ", 9)) fwReplyCheck(line + 9);
        if (!strncmp(line, "FW BEGIN ", 9)) fwRunUpdate(line + 9);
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
  Serial2.flush();  // 返事を送り終えてから寝る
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

// 本体が受信係を使わない間の待機。Bluetooth は起動しない。"WAKE" を受信したら再起動する（戻らない）。
// 送るのは、"PING" への返事と、ファーム更新の返事だけ
void standbyUntilWake() {
  Serial2.setRxBufferSize(FW_RX_BUFFER);  // ファーム更新のブロックを受けるため。begin より前に呼ぶ
  Serial2.begin(FW_BASE_BAUD, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);
  gpio_set_pull_mode((gpio_num_t)UART_RX_PIN, GPIO_PULLUP_ONLY);
  gpio_sleep_sel_dis((gpio_num_t)UART_RX_PIN);  // ライトスリープ中も、プルアップを効かせたままにする
  gpio_sleep_sel_dis((gpio_num_t)UART_TX_PIN);  // ライトスリープ中も、送信の線を HIGH のままにする
  gpio_sleep_sel_dis((gpio_num_t)LED_PIN);      // ライトスリープ中も、LED を消したままにする
  gpio_sleep_sel_dis((gpio_num_t)POWER_LED_PIN);  // 同上
  Serial.println("Standby: waiting for player");
  fwConfirmRunning();
  while (!waitForWake(WAKE_LISTEN_MS)) sleepUntilReceive();
  LOGT("Standby: wake, restarting");
  Serial.flush();
  esp_restart();
}

// 再生の再開を始める。firstMs: 最初に指示するまでの時間、force: 最初の指示は、再生状態を見ずに送る
void startResumePlay(uint32_t firstMs, bool force) {
  resumePlay = true;
  resumeWasConnected = false;
  resumeWasReady = false;
  resumeTries = 0;
  resumeFirstMs = firstMs;
  resumeForce = force;
}

// 維持している間の一時停止の指示（AVRCP の準備ができていなければ、何もしない）
void sendHoldPause() {
  if (!avrcReady) return;
  holdPauseTries++;
  holdPauseMs = millis();
  LOGT("Hold: pause %d/%d", holdPauseTries, HOLD_PAUSE_TRIES);
  a2dpSink.pause();
}

// 本体が Bluetooth 入力モードを抜けた（"IDLE"）。続けて何度届いても、維持の時間は延びない
void startHold() {
  if (holding) return;
  if (!phoneConnected) enterStandby();  // 維持する接続が無い（戻らない）
  holding = true;
  holdStartMs = millis();
  holdResume = isPhonePlaying() || resumePlay;  // 再開の途中で抜けた場合も、次に戻ったときに再開する
  resumePlay = false;
  holdPauseSeen = false;
  holdPauseTries = 0;
  LOGT("Hold: start (%s)", holdResume ? "playing" : "not playing");
  if (holdResume) sendHoldPause();
}

// 維持している間に、本体がモードに戻った
void endHold() {
  holding = false;
  statusChanged = true;  // 本体がすぐに接続状態を知るように
  LOGT("Hold: back (%s)", holdResume ? "resume" : "no resume");
  if (!holdResume) return;
  // 一時停止を確認する前に戻った場合は、通知がまだ「再生中」のままのことがあるので、少し待って必ず指示する
  if (holdPauseSeen) startResumePlay(0, false);
  else startResumePlay(RESUME_FIRST_MS, true);
}

// 接続を維持している間の処理（待たない）
void pollHold() {
  if (!holding) return;
  if (!phoneConnected) {  // スマートフォンから切断した場合は、再開しない
    LOGT("Hold: disconnected");
    holding = false;
    enterStandby();
  }
  if (millis() - holdStartMs >= HOLD_MS) {
    LOGT("Hold: expired");
    enterStandby();
  }
  if (!holdResume) return;
  if (!holdPauseTries) {  // AVRCP の準備を待っている
    sendHoldPause();
    return;
  }
  if (millis() - holdPauseMs < HOLD_SETTLE_MS) return;
  if (!isPhonePlaying()) {
    holdPauseSeen = true;
  } else if (holdPauseSeen) {  // 一時停止した後に再生された：利用者の操作に任せる
    holdResume = false;
    LOGT("Hold: played on phone");
  } else if (holdPauseTries < HOLD_PAUSE_TRIES) {
    sendHoldPause();
  }
}

// 本体から受信した1行を処理する。形式の合わない行は無視する
void handlePlayerLine(const char* line, unsigned long& playerMs, bool& playerHeard) {
  int volume = -1, end = -1;
  const bool isVolume = sscanf(line, "VOL %d%n", &volume, &end) == 1 && end >= 0 && !line[end] && volume >= 0 && volume <= 127;
  static const char* const commands[] = { "PING", "SLEEP", "IDLE", "WAKE", "BT", "NEXT", "PREV" };
  bool known = isVolume || !strncmp(line, "FW CHECK ", 9) || !strncmp(line, "FW BEGIN ", 9);
  for (const char* command : commands) known = known || !strcmp(line, command);
  if (!known) return;
  playerLineMs = millis();

  if (!strcmp(line, "PING")) {
    sendPong();
  } else if (!strncmp(line, "FW CHECK ", 9)) {
    fwReplyCheck(line + 9);
  } else if (!strncmp(line, "FW BEGIN ", 9)) {
    // 更新は Bluetooth を止めて行うので、待機に入る。本体が送り直す "FW BEGIN" を、待機中に受ける
    FwRequest request;
    if (!fwParseBegin(line + 9, request) || request.version == FW_VERSION) return;
    LOGT("FW: update requested");
    enterStandby();
  } else if (!strcmp(line, "SLEEP")) {
    enterStandby();
  } else if (!strcmp(line, "IDLE")) {
    playerHeard = false;  // 本体は音量をかけていない
    startHold();
  } else if (!strcmp(line, "WAKE")) {
    if (holding) endHold();
  } else if (!strcmp(line, "BT")) {
    playerHeard = true;
    playerMs = millis();
  } else if (!strcmp(line, "NEXT") || !strcmp(line, "PREV")) {
    if (!phoneConnected) return;
    const bool next = line[0] == 'N';
    Serial.println(next ? "Player: next track" : "Player: previous track");
    if (next) a2dpSink.next();  // ボタンを押して離すまで、約 0.1 秒かかる
    else a2dpSink.previous();
  } else if (isVolume) {
    if (!phoneConnected) return;
    Serial.printf("Player volume: %d\n", volume);
    sendVolumeToPhone(volume);
  }
}

// 各コアの負荷（%）を測って、本体に送る（待たない）。測り方は、本体の diagSample（Project9/Diag.h）と同じで、
// アイドルタスクが動いた時間（FreeRTOS の実行時間の統計。単位はマイクロ秒）から求める
void pollCpuLoad() {
  static uint32_t lastIdle[2];
  static uint32_t lastUs = 0;
  const uint32_t nowUs = (uint32_t)esp_timer_get_time();
  const uint32_t elapsed = nowUs - lastUs;
  if (lastUs != 0 && elapsed < CPU_INTERVAL_MS * 1000) return;
  int load[2];
  for (int core = 0; core < 2; core++) {
    TaskStatus_t status;
    vTaskGetInfo(xTaskGetIdleTaskHandleForCore(core), &status, pdFALSE, eReady);
    const uint32_t idle = (uint32_t)status.ulRunTimeCounter;
    const int idlePercent = (int)((uint64_t)(idle - lastIdle[core]) * 100 / elapsed);
    load[core] = 100 - constrain(idlePercent, 0, 100);
    lastIdle[core] = idle;
  }
  if (lastUs != 0) Serial2.printf("CPU %d %d\n", load[0], load[1]);  // 最初の1回は、基準を取るだけにする
  lastUs = nowUs;
}

// 本体との通信（待たない）
void pollPlayer() {
  static char line[FW_LINE_SIZE];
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

  if (millis() - playerLineMs >= PLAYER_SILENCE_MS) {  // 受信した分を読んだ後で調べる
    LOGT("Player: silent, standby");
    enterStandby();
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
  pollTrackInfo(playerHeard);  // 状態の後に送る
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
  pollCpuLoad();
}

// 起動時の再接続（待たない）。接続中や、スマートフォンから接続してきている間は要求しない
void pollBootReconnect() {
  static int tries = 0;
  if (!bootReconnect || !a2dpReady) return;
  if (a2dpSink.get_connection_state() != ESP_A2D_CONNECTION_STATE_DISCONNECTED) return;
  const uint32_t since = linkEventMs;
  const uint32_t waitMs = !tries ? BOOT_RECONNECT_FIRST_MS
                          : tries <= BOOT_RECONNECT_QUICK_RETRIES ? BOOT_RECONNECT_QUICK_MS
                                                                  : BOOT_RECONNECT_INTERVAL_MS;
  if (millis() - since < waitMs) return;

  if (tries >= BOOT_RECONNECT_TRIES) {
    bootReconnect = false;
    LOGT("Reconnect: gave up");
    return;
  }
  tries++;
  linkEventMs = millis();
  LOGT("Reconnect: try %d/%d", tries, BOOT_RECONNECT_TRIES);
  if (!a2dpSink.requestReconnect()) LOGT("Reconnect: request failed");
}

// 再生の再開を終える（再生が始まったときも、あきらめるときも）
void endResumePlay(const char* reason) {
  resumePlay = false;
  LOGT("Resume: %s", reason);
}

// 再生の再開（待たない）。待機からの復帰では、起動時の再接続でつながった1回だけ行う。
// つながらなかったときや切れたときはやめる（後で接続しても、再生を指示しない）
void pollResumePlay() {
  if (!resumePlay) return;

  const bool reconnecting = bootReconnect;  // 接続の通知と競合しないように、phoneConnected より先に読む
  if (!phoneConnected) {
    if (resumeWasConnected) endResumePlay("cancelled (disconnected)");
    else if (!reconnecting) endResumePlay("cancelled (not connected)");
    return;
  }
  if (!resumeWasConnected) {
    resumeWasConnected = true;
    resumeStepMs = millis();
  }
  if (!avrcReady) {
    if (millis() - resumeStepMs >= RESUME_AVRC_WAIT_MS) endResumePlay("gave up (AVRCP not ready)");
    return;
  }
  if (!resumeWasReady) {
    resumeWasReady = true;
    resumeStepMs = millis();
  }
  // 指示した後は、再生が始まったらすぐに終える（直後に利用者が止めても、指示し直さない）
  const bool stale = resumeForce && resumeTries <= 1;  // 再生状態が、一時停止する前のままかもしれない
  if (resumeTries && !stale && isPhonePlaying()) {
    endResumePlay("playing");
    return;
  }
  if (millis() - resumeStepMs < (resumeTries ? RESUME_RETRY_MS : resumeFirstMs)) return;
  if (!(resumeForce && !resumeTries) && isPhonePlaying()) {
    endResumePlay("already playing");
    return;
  }
  if (resumeTries >= RESUME_TRIES) {
    endResumePlay("gave up");
    return;
  }
  resumeTries++;
  resumeStepMs = millis();
  LOGT("Resume: play %d/%d", resumeTries, RESUME_TRIES);
  a2dpSink.play();
}

void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(POWER_LED_PIN, OUTPUT);
  digitalWrite(POWER_LED_PIN, LOW);  // 待機するかが決まるまで、消しておく
  Serial.begin(115200);
  Serial.println();
  LOGT("=== Bluetooth A2DP receiver ===");
  LOGT("Firmware: %d.%02d (%s)", FW_VERSION / 100, FW_VERSION % 100, FW_MARKER);

  // 本体の指示などで再起動したときは、待機する。電源を入れたときやリセットしたときは、通常どおり起動する
  // （本体が Bluetooth 入力モードでなければ、状態を送った返事の "IDLE" で、接続前なら待機する）
  const bool swReset = esp_reset_reason() == ESP_RST_SW;
  const bool standby = swReset && standbyMagic == STANDBY_MAGIC;
  standbyMagic = 0;
  // 更新した直後の最初の起動（確定前）。確定できないまま止まったら、見張りが再起動して、前のプログラムに戻る
  const bool verifying = fwPendingVerify();
  if (verifying) {
    fwVerifyWatchdogStart();
    LOGT("FW: self-check (%s)", standby ? "then standby" : "normal start");
  }
  if (standby && !verifying) standbyUntilWake();
  const bool verifyToStandby = standby && verifying;  // 自己診断のあとで待機に入る（resumeMagic は次の復帰に残す）
  ledsBegin();
  ledSet(POWER_LED_PIN, true);  // ここから先は、起きている
  ledBreathTicker.attach_ms(LED_BREATH_STEP_MS, ledBreathStep);
  // 待機から復帰する再起動でだけ、再開する（待機する起動では、ここまで来ないので resumeMagic は残る）
  if (!verifyToStandby) {
    resumePlay = swReset && resumeMagic == RESUME_MAGIC;
    resumeMagic = 0;
  }
  if (resumePlay) LOGT("Resume: pending");

  Serial2.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);
  gpio_set_pull_mode((gpio_num_t)UART_RX_PIN, GPIO_PULLUP_ONLY);  // 未配線のときに、ノイズを拾わないようにする

  // 音声が無い間も、クロックと無音を出し続ける
  i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
  if (!i2s.begin(I2S_MODE_STD, 44100, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S initialization failed");
    fwBootFailed();
  }

  a2dpSink.set_on_connection_state_changed(onConnectionState);
  a2dpSink.set_on_audio_state_changed(onAudioState);
  a2dpSink.set_sample_rate_callback(onSampleRate);
  a2dpSink.set_volume_control(&volumeControl);
  a2dpSink.set_avrc_connection_state_callback(onAvrcState);
  a2dpSink.set_avrc_rn_playstatus_callback(onPlayStatus);
  a2dpSink.set_avrc_rn_volumechange(onPhoneVolume);
  a2dpSink.set_avrc_rn_volumechange_completed(onVolumeNotifyRegistered);
  a2dpSink.set_avrc_metadata_attribute_mask(ESP_AVRC_MD_ATTR_TITLE | ESP_AVRC_MD_ATTR_ARTIST);
  a2dpSink.set_avrc_metadata_callback(onMetadata);
  a2dpSink.set_avrc_rn_track_change_callback(onTrackChange);
  a2dpSink.set_reconnect_delay(0);  // start() 内の待ち（初期値 1 秒）は不要。接続は pollBootReconnect で要求する
  // 電源を入れ直したときは、前の相手に接続し直す。自己診断のあとで待機に入る起動では、接続しない
  a2dpSink.start(BT_NAME, !verifyToStandby);
  if (esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED) {
    Serial.println("Bluetooth start failed");
    fwBootFailed();
  }
  fwConfirmRunning();
  if (verifyToStandby) {
    LOGT("FW: self-check passed, standby");
    disconnectPhone();  // 起動の間に、スマートフォンのほうから接続された場合
    restartToStandby();
  }
  const bool hasLast = a2dpSink.hasLastDevice();
  if (!hasLast) bootReconnect = false;
  Serial.printf("Last device: %s\n", hasLast ? "saved" : "none");
  LOGT("Waiting for connection: %s", BT_NAME);
  playerLineMs = millis();
}

void loop() {
  pollBootReconnect();
  pollPlayer();
  pollHold();
  pollResumePlay();
  delay(10);
}
