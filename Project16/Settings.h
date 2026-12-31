// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// WiFi の設定は config.h（親だけ）、思考の調整値は Ai.h、返事を待つ時間は Match.h の先頭にある

// ========== 共通 ==========
const int SERIAL_BAUDRATE = 115200;
const uint32_t LINK_BAUD = 2000000;                 // 親と子の UART の速度。両方のボードで合わせる
const uint32_t THINK_STACK = 16384;                 // 思考タスクのスタック（バイト）。最も深い再帰で約 9KB
const unsigned long THINK_YIELD_MS = 1000;          // 考えている間も、この間隔でコア0 の IDLE を動かす（タスクウォッチドッグは 5秒）

#if CONFIG_IDF_TARGET_ESP32S3

// ========== 子との通信（Project4 で使っていないピン） ==========
const int CHILD_RX_PIN = 13;                        // ← 子の GPIO17
const int CHILD_TX_PIN = 14;                        // → 子の GPIO16
const unsigned long PING_INTERVAL_MS = 1000;
const unsigned long PONG_TIMEOUT_MS = 3000;         // 返事がこれだけ無ければ切断とみなす

// ========== LED（使わないので、起動時に消す） ==========
const int RGB_LED_PIN = 48;                         // 基板の WS2812。DevKitC-1 v1.0 は 48、v1.1 は 38
const int PLAY_LED_PIN = 1;                         // Project4 の再生中の表示。LOW で点灯
const int WIFI_LED_PIN = 2;                         // Project4 の WiFi の表示。LOW で点灯

#else

// ========== 親との通信 ==========
const int LINK_RX_PIN = 16;                         // ← 親の GPIO14
const int LINK_TX_PIN = 17;                         // → 親の GPIO13
const unsigned long REPORT_INTERVAL_MS = 5000;      // 状況をシリアルに出す間隔

#endif

#endif  // SETTINGS_H
