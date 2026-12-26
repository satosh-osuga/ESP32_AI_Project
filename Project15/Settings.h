// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// 時間軸の一覧とトリガーの位置は Wave.h の先頭にある

// ========== 共通 ==========
const int SERIAL_BAUDRATE = 115200;
const uint32_t LINK_BAUD = 2000000;                 // 親と子の UART の速度。両方のボードで合わせる

// 入力電圧 = (ADC の mV − INPUT_OFFSET_MV) ÷ INPUT_GAIN。CH1、CH2 の順
// 直結（0.15〜2.45V）は GAIN=1.0、OFFSET=0
// 入力回路（10k で受けて、68k を 3.3V へ、8.2k を GND へ）を付けたら、計算値は GAIN=0.4225、OFFSET=205
const float INPUT_GAIN[] = { 1.0, 1.0 };
const float INPUT_OFFSET_MV[] = { 0, 0 };
const float MIN_SWING_MV = 100;                     // 振幅（入力の電圧）がこれ未満なら、トリガーと周波数の対象にしない

#if CONFIG_IDF_TARGET_ESP32S3

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t LEFT_PINS[] = { 39 };                 // 時間軸を短く
const uint8_t RIGHT_PINS[] = { 1 };                 // 時間軸を長く
const uint8_t UP_PINS[] = { 41 };                   // 縦を拡大
const uint8_t DOWN_PINS[] = { 40 };                 // 縦を縮小
const uint8_t MODE_PINS[] = { 13 };                 // 両方、CH1、CH2 の切り替え
const uint8_t HOLD_PINS[] = { 21, 42 };             // RUN と HOLD：本体のボタン、外付けスイッチ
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
const unsigned long OFF_MS = 600000;                // 操作が無い時間がこれを超えたら、画面を消して測定を止める

// ========== 子との通信 ==========
const unsigned long PING_INTERVAL_MS = 1000;
const unsigned long PONG_TIMEOUT_MS = 3000;         // 返事がこれだけ無ければ切断とみなす
const unsigned long REQUEST_MARGIN_MS = 500;        // 再要求までの時間のうち、測定の時間に足す余裕
const int CHILD_RX_PIN = 3;                         // ← 子の GPIO17
const int CHILD_TX_PIN = 43;                        // → 子の GPIO16

// ========== その他 ==========
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）
const unsigned long REPORT_INTERVAL_MS = 2000;      // 状況をシリアルに出す間隔

#else

// ========== 測定（ADC1 のピンだけが使える） ==========
const int INPUT_PINS[] = { 34, 35 };                // CH1、CH2

// ========== テスト信号（入力とジャンパー線でつないで試す） ==========
const int TEST1_PIN = 27;                           // 1kHz、デューティ50%
const int TEST2_PIN = 13;                           // 2kHz、デューティ25%

// ========== 親との通信（Project10 と同じ配線） ==========
const int LINK_RX_PIN = 16;                         // ← 親の GPIO43
const int LINK_TX_PIN = 17;                         // → 親の GPIO3
const unsigned long REPORT_INTERVAL_MS = 5000;      // 状況をシリアルに出す間隔

#endif

#endif  // SETTINGS_H
