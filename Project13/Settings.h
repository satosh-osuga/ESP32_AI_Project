// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ========== 共通 ==========
const int SERIAL_BAUDRATE = 115200;
const uint32_t LINK_BAUD = 2000000;                 // 親と子の UART の速度。両方のボードで合わせる

#if CONFIG_IDF_TARGET_ESP32S3

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t NEXT_PINS[] = { 21, 42 };             // 次の場所へ：本体のボタン、外付けスイッチ
const unsigned long DEBOUNCE_MS = 30;               // チャタリング除去時間

// ========== 画面（T-Display-S3 AMOLED V1.0 / 1.91インチ / RM67162 QSPI） ==========
const int TFT_CS_PIN = 6;
const int TFT_SCK_PIN = 47;
const int TFT_D0_PIN = 18;
const int TFT_D1_PIN = 7;
const int TFT_D2_PIN = 48;
const int TFT_D3_PIN = 5;
const int TFT_RST_PIN = 17;
const uint8_t DISPLAY_ROTATION = 3;                 // 横向き。上下が逆なら 1
const uint8_t BRIGHTNESS_NORMAL = 160;              // 通常の明るさ（0-255）
const unsigned long FLUSH_INTERVAL_MS = 250;        // 計算中に画面を更新する間隔。短いほど、親の計算が遅くなる
const unsigned long TINT_MS = 2000;                 // 完成後、担当の色のまま見せる時間
const unsigned long SHOW_MS = 4000;                 // 通常の配色で見せる時間
const unsigned long OFF_MS = 600000;                // 操作が無い時間がこれを超えたら、画面を消して計算を止める

// ========== 子との通信（つなぐのは1枚目の子だけ） ==========
const int LINK_RX_PIN = 3;                          // ← 子の GPIO17
const int LINK_TX_PIN = 43;                         // → 子の GPIO16
const unsigned long PING_INTERVAL_MS = 1000;
const unsigned long PONG_TIMEOUT_MS = 3000;         // 返事がこれだけ無ければ切断とみなす
const unsigned long JOB_TIMEOUT_MS = 8000;          // 最も重いタイルを先渡しの分だけ待っても、余裕のある時間

// ========== その他 ==========
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）

#else

// ========== 上流との通信（1枚目は親につなぐ。Project10 と同じ配線） ==========
const int LINK_RX_PIN = 16;                         // ← 親の GPIO43、または前の子の GPIO19
const int LINK_TX_PIN = 17;                         // → 親の GPIO3、または前の子の GPIO18

// ========== 下流との通信（次の子。無ければ未接続でよい。RX のプルアップは begin が有効にする） ==========
const int DOWN_RX_PIN = 18;                         // ← 次の子の GPIO17
const int DOWN_TX_PIN = 19;                         // → 次の子の GPIO16
const unsigned long REPORT_INTERVAL_MS = 5000;      // 処理したタイル数をシリアルに出す間隔

#endif

#endif  // SETTINGS_H
