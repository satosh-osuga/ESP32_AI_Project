// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ========== Bluetooth ==========
const char* BLE_DEVICE_NAME = "T-Display Shutter";  // iPhone の Bluetooth 設定に表示される名前

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t SHUTTER_PINS[] = { 21, 42 };          // シャッター：本体のボタン、外付けスイッチ
const uint8_t POWER_PINS[] = { 0, 13 };             // 長押しでスリープ、押すと復帰：本体の BOOT、外付けスイッチ（RTC対応の 0-21）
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
