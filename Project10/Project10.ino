// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Bluetooth 受信係（初代 ESP32-WROOM-32）。
// スマートフォンの音を Bluetooth（A2DP シンク）で受け、I2S マスターとして本体（Project9、ESP32-S3）へ送る。
// I2S は 16bit・ステレオ、Philips 形式。本体側（Project9/BtInput.h）と合わせること。
// ライブラリ：ESP32-A2DP（libraries/ESP32-A2DP）。I2S はボードパッケージの ESP_I2S を使う。

#include <ESP_I2S.h>
#include <BluetoothA2DPSink.h>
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

I2SClass i2s;
BluetoothA2DPSink a2dpSink(i2s);

// 接続状態が変わったとき
void onConnectionState(esp_a2d_connection_state_t state, void*) {
  Serial.printf("Connection: %s\n", a2dpSink.to_str(state));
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

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("=== Bluetooth A2DP receiver ===");

  // 音声が無い間も、クロックと無音を出し続ける
  i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
  if (!i2s.begin(I2S_MODE_STD, 44100, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S initialization failed");
    while (true) delay(1000);
  }

  a2dpSink.set_on_connection_state_changed(onConnectionState);
  a2dpSink.set_on_audio_state_changed(onAudioState);
  a2dpSink.set_sample_rate_callback(onSampleRate);
  a2dpSink.start(BT_NAME, true);  // 電源を入れ直したときは、前の相手に接続し直す
  if (esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED) {
    Serial.println("Bluetooth start failed");
    while (true) delay(1000);
  }
  Serial.printf("Waiting for connection: %s\n", BT_NAME);
}

void loop() {
  delay(1000);
}
