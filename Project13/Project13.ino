// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project13 : マンデルブロ集合の分散計算（T-Display-S3 AMOLED ＋ ESP32-WROOM-32）
//
// 画像を54枚のタイルに分け、UART でつないだボードで手分けして計算する。同じスケッチを両方のボードに書き込む。
// ESP32-S3 用にコンパイルすると親（画面、割り振り、計算）、ESP32 用なら子（計算だけ）になる。
// 配線は Project9（親）と Project10（子）の UART をそのまま使う。I2S の線と DAC は使わない。
//
//   Settings.h   ピンと調整値
//   Mandel.h     計算（親と子で共通）
//   Link.h       UART の通信形式（親と子で共通）
//   Master.h     親
//   Worker.h     子
//   Button.h     ボタン（親）

#include "Settings.h"
#include "Mandel.h"
#include "Link.h"

static bool selfTestOk = false;  // 起動時のメッセージは見逃しやすいので、失敗は定期的な出力にも付ける

#if CONFIG_IDF_TARGET_ESP32S3
#include "Master.h"
#elif CONFIG_IDF_TARGET_ESP32
#include "Worker.h"
#else
#error "ESP32-S3 (master) or ESP32 (worker) only"
#endif

static bool feedAll(LinkParser& p, const uint8_t* data, size_t len) {
  bool complete = false;
  for (size_t i = 0; i < len; i++) complete = linkFeed(p, data[i]);
  return complete;
}

// 関数はテンプレートで渡す（引数で渡すと、最適化が変わって mandelPixel の命令が増える）
template <uint8_t (*pixel)(int32_t, int32_t, int)>
static bool pixelTest() {
  const int32_t ONE = 1 << 28;
  if (pixel(0, 0, 500) != 0) return false;         // 内側
  if (pixel(-2 * ONE, 0, 500) != 0) return false;  // 内側の端（|z| = 2 のまま）
  if (pixel(2 * ONE, 0, 500) != 3) return false;   // 0 → 2 → 6 で、2回目に発散
  return pixel(ONE, 0, 500) == 4;                  // 0 → 1 → 2 → 5 で、3回目に発散
}

static bool selfTest() {
  if (!pixelTest<mandelPixel>()) return false;
#if CONFIG_IDF_TARGET_ESP32S3
  if (!pixelTest<mandelPixelIram>()) return false;
#endif

  LinkParser p = {};
  uint8_t frame[LINK_MAX_FRAME];
  const Job job = { 0x12345678, 53, 2000, -(1 << 28), 1 << 28, 16 };
  const size_t len = linkBuild(frame, LINK_JOB, &job);
  const uint8_t noise[] = { 0x00, LINK_SYNC0, LINK_SYNC1, LINK_JOB, 0xFF, 0xFF, LINK_SYNC0 };  // 長さが不正なフレームと、余分な同期
  if (feedAll(p, noise, sizeof(noise))) return false;
  if (!feedAll(p, frame, len) || memcmp(p.buf + LINK_HEADER, &job, sizeof(job)) != 0) return false;
  frame[LINK_HEADER] ^= 1;
  if (feedAll(p, frame, len) || p.crcErrors != 1) return false;
  frame[LINK_HEADER] ^= 1;
  return feedAll(p, frame, len);  // 壊れたフレームの次は、また受け取れる
}

void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  selfTestOk = selfTest();
  Serial.println(selfTestOk ? "Self test OK" : "SELF TEST FAILED");
  roleSetup();
}

void loop() {
  roleLoop();
}
