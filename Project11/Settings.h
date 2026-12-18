// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ========== WiFi スキャン（接続はしない） ==========
const char* WIFI_COUNTRY = "JP";                    // 国コード。JP で 1-14ch をスキャンする
const unsigned long SCAN_INTERVAL_MS = 3000;        // スキャンを始める間隔（前回の開始から）
const uint32_t SCAN_MS_PER_CHANNEL = 120;           // 1チャンネルあたりのスキャン時間
const bool SCAN_SHOW_HIDDEN = true;                 // SSID を隠した AP も数える
const int RSSI_MIN = -100;                          // バーの高さ 0 とする強さ（dBm）
const int RSSI_MAX = -30;                           // バーの高さ最大とする強さ（dBm）
const int RSSI_GOOD = -60;                          // これ以上は緑
const int RSSI_FAIR = -75;                          // これ以上は黄、未満は赤
const float BAR_SMOOTHING = 0.2f;                   // バーが目標値に近づく割合（1フレームごと、1.0 で即時）
const unsigned long FRAME_MS = 33;                  // バーが動いている間の描画間隔

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t WAKE_PINS[] = { 21 };                 // 押すと減光を解除：本体のボタン
const uint8_t POWER_PINS[] = { 0 };                 // 長押しでスリープ、押すと復帰：本体の BOOT（RTC対応の 0-21）
const unsigned long DEBOUNCE_MS = 30;               // チャタリング除去時間
const unsigned long LONG_PRESS_MS = 700;            // 長押しとみなす時間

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
const uint8_t BRIGHTNESS_DIM = 40;                  // 減光時の明るさ
const unsigned long DIM_MS = 30000;                 // 操作が無い時間がこれを超えたら減光
const unsigned long SHIFT_INTERVAL_MS = 60000;      // 焼き付き対策で表示位置をずらす間隔
const unsigned long AUTO_SLEEP_MS = 600000;         // 操作が無い時間がこれを超えたらスリープ（0 で無効）

// ========== バッテリー電圧（GPIO4 のADCに1/2に分圧されて入る） ==========
const int BATTERY_ADC_PIN = 4;
const int BATTERY_EMPTY_MV = 3300;                  // この電圧を 0% とする
const int BATTERY_FULL_MV = 4200;                   // この電圧を 100% とする
const int BATTERY_SAMPLES = 16;                     // 1回の測定で平均する回数
const unsigned long BATTERY_INTERVAL_MS = 10000;    // 測り直す間隔
const int BATTERY_LOW_PERCENT = 20;                 // これ以下は赤で表示

// ========== その他 ==========
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）
const int SERIAL_BAUDRATE = 115200;

#endif  // SETTINGS_H
