// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// WiFi の設定は config.h（親だけ）、思考の調整値は Ai.h、返事を待つ時間は Match.h の先頭にある

// ========== 共通 ==========
const int SERIAL_BAUDRATE = 115200;
const uint32_t LINK_BAUD = 2000000;                 // 親と子の UART の速度。両方のボードで合わせる
const uint32_t THINK_STACK = 16384;                 // 思考タスクのスタック（バイト）。最も深い再帰で約 5KB
const unsigned long THINK_YIELD_MS = 1000;          // 考えている間も、この間隔でコア0 の IDLE を動かす（タスクウォッチドッグは 5秒）

#if CONFIG_IDF_TARGET_ESP32S3

// ========== 子との通信（Project4 で使っていないピン） ==========
const int CHILD_RX_PIN = 13;                        // ← 子の GPIO17
const int CHILD_TX_PIN = 14;                        // → 子の GPIO16
const unsigned long PING_INTERVAL_MS = 1000;
const unsigned long PONG_TIMEOUT_MS = 3000;         // 返事がこれだけ無ければ切断とみなす

#else

// ========== 親との通信 ==========
const int LINK_RX_PIN = 16;                         // ← 親の GPIO14
const int LINK_TX_PIN = 17;                         // → 親の GPIO13
const unsigned long REPORT_INTERVAL_MS = 5000;      // 状況をシリアルに出す間隔

#endif

#endif  // SETTINGS_H
