// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project14 : 迷路の自動対戦（T-Display-S3 AMOLED ＋ ESP32-WROOM-32）
//
// エサを食べて逃げるランナー1匹と、追いかけるおばけ3匹を、2つのチップが1ラウンドずつ交代で受け持つ。同じスケッチを両方のボードに書き込む。
// ESP32-S3 用にコンパイルすると親（審判、画面、自分の思考）、ESP32 用なら子（思考だけ）になる。
// 配線は Project13 と同じ。
//
//   Settings.h   ピンと調整値
//   Game.h       迷路、盤面、ルール（親と子で共通）
//   Ai.h         次の手の思考（親と子で共通）
//   Think.h      思考タスク（親と子で共通）
//   Link.h       UART の通信形式（親と子で共通）
//   Master.h     親
//   Worker.h     子
//   Button.h     ボタン（親）

#include "Settings.h"

// 既定の最適化（サイズ優先）では試行の回数が減るので、ルールと思考だけ速度を優先する
#pragma GCC push_options
#pragma GCC optimize("O2")
#include "Game.h"
#include "Ai.h"
#pragma GCC pop_options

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

static bool linkTest() {
  static LinkParser p = {};
  uint8_t frame[LINK_MAX_FRAME];
  Job job = { 0x12345678, SIDE_GHOSTS, {} };
  boardInit(job.board);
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
  if (!mazeInit()) {
    Serial.println("Memory init failed");
    while (true) delay(1000);
  }
  selfTestOk = mazeTest() && contactTest() && linkTest();
  Serial.println(selfTestOk ? "Self test OK" : "SELF TEST FAILED");
  roleSetup();
}

void loop() {
  roleLoop();
}
