// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ルールの調整値（効き目の長さなど）は Game.h、思考の調整値は Ai.h の先頭にある

// ========== 共通 ==========
const int SERIAL_BAUDRATE = 115200;
const uint32_t LINK_BAUD = 2000000;                 // 親と子の UART の速度。両方のボードで合わせる
const unsigned long THINK_MS = 90;                  // 1手の持ち時間。どちらも、自分のチップで考え始めてからの時間

#if CONFIG_IDF_TARGET_ESP32S3

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t PLAY_PINS[] = { 21, 42 };             // 一時停止と再開、長押しで最初から：本体のボタン、外付けスイッチ
const unsigned long DEBOUNCE_MS = 30;               // チャタリング除去時間
const unsigned long LONG_PRESS_MS = 1000;           // これ以上押したら長押し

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
const unsigned long IDLE_FLUSH_MS = 250;            // 動きが無いときに画面を更新する間隔
const unsigned long OFF_MS = 600000;                // 操作が無い時間がこれを超えたら、画面を消して対戦を止める

// ========== 対戦の進行 ==========
const unsigned long TICK_MS = 120;                  // 1マス進む時間。THINK_MS と通信の時間より長くする
const unsigned long ROUND_SHOW_MS = 2000;           // ラウンドの結果を見せる時間
const unsigned long MATCH_SHOW_MS = 5000;           // 試合の結果を見せる時間

// ========== 子との通信 ==========
const unsigned long PING_INTERVAL_MS = 1000;
const unsigned long PONG_TIMEOUT_MS = 3000;         // 返事がこれだけ無ければ切断とみなす
const int CHILD_RX_PIN = 3;                         // ← 子の GPIO17
const int CHILD_TX_PIN = 43;                        // → 子の GPIO16

// ========== その他 ==========
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）

#else

// ========== 親との通信（Project10 と同じ配線） ==========
const int LINK_RX_PIN = 16;                         // ← 親の GPIO43
const int LINK_TX_PIN = 17;                         // → 親の GPIO3
const unsigned long REPORT_INTERVAL_MS = 5000;      // 状況をシリアルに出す間隔

#endif

#endif  // SETTINGS_H
