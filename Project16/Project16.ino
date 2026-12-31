// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project16 : Web 画面の将棋（ESP32-S3 DevKit ＋ ESP32-WROOM-32）
//
// 先手と後手に、人、ESP32-S3、ESP32 を選んで対局する。同じスケッチを両方のボードに書き込む。
// ESP32-S3 用にコンパイルすると親（審判、Web 画面、自分の思考）、ESP32 用なら子（思考だけ）になる。
// 子が無くても、人と ESP32-S3 だけで対局できる。
//
//   Settings.h   ピンと調整値
//   Shogi.h      局面とルール（親と子で共通）
//   Ai.h         次の手の思考（親と子で共通）
//   EvalTable.h  評価の点の表（親と子で共通）
//   Think.h      思考タスク（親と子で共通）
//   Link.h       UART の通信形式（親と子で共通）
//   Match.h      対局の進行と審判（親）
//   KifuText.h   棋譜の文字列と検査（親）
//   Kifu.h       棋譜の保存、読み込みと時刻同期（親）
//   KomaSound.h  駒音のファイル（親）
//   Web.h        WiFi と Web サーバー（親）
//   IndexHtml.h  Web 画面（親）
//   Master.h     親
//   Worker.h     子
//   config.h     WiFi の設定（親。config.example.h から作る）

#include "Settings.h"

// 既定の最適化（サイズ優先）では読める局面が減るので、ルールと思考だけ速度を優先する
#pragma GCC push_options
#pragma GCC optimize("O2")
#include "Shogi.h"
#include "Ai.h"
#pragma GCC pop_options

static bool selfTestOk = false;  // 起動時のメッセージは見逃しやすいので、失敗は後の出力にも付ける

#include "Link.h"
#include "Think.h"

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
  static uint8_t frame[LINK_MAX_FRAME];
  static Job job;
  job.seq = 0x12345678;
  job.count = MAX_MOVES;
  for (int i = 0; i < MAX_MOVES; i++) job.moves[i] = i * 163;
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
  tablesInit();
  const unsigned long startMs = millis();
  const bool shogiOk = shogiTest(searchGame);
  const bool linkOk = linkTest();
  selfTestOk = shogiOk && linkOk;
  Serial.printf("Self test: shogi %s, link %s (%lu ms)\n", shogiOk ? "OK" : "FAILED", linkOk ? "OK" : "FAILED", millis() - startMs);
  if (!thinkBegin()) {
    Serial.println("Memory init failed");
    while (true) delay(1000);
  }
  roleSetup();
}

void loop() {
  roleLoop();
}
