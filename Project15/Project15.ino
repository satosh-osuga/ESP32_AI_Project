// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project15 : 簡易デジタルオシロスコープ（T-Display-S3 AMOLED ＋ ESP32-WROOM-32）
//
// ESP32 の ADC で2チャンネルの波形を測り、T-Display-S3 に表示する。同じスケッチを両方のボードに書き込む。
// ESP32-S3 用にコンパイルすると親（画面、ボタン、周波数と電圧の計算）、ESP32 用なら子（測定、トリガー、テスト信号）になる。
// 親と子の配線は Project13、14 と同じ。
//
//   Settings.h   ピンと調整値
//   Wave.h       時間軸、トリガー、周波数（親と子で共通）
//   Link.h       UART の通信形式（親と子で共通）
//   Master.h     親
//   Worker.h     子
//   Button.h     ボタン（親）

#include "Settings.h"
#include "Wave.h"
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
  std::vector<LinkParser> parsers(1);  // 大きいので、スタックに置かない
  std::vector<Frame> frames(1);
  std::vector<uint8_t> buf(LINK_MAX_FRAME);
  LinkParser& p = parsers[0];
  Frame& f = frames[0];
  f.seq = 0x12345678;
  f.channels = CHANNELS_BOTH;
  for (int i = 0; i < POINTS; i++) {
    f.mv[0][i] = i;
    f.mv[1][i] = 3000 - i;
  }
  const size_t len = linkBuild(buf.data(), LINK_FRAME, &f);
  const uint8_t noise[] = { 0x00, LINK_SYNC0, LINK_SYNC1, LINK_FRAME, 0xFF, 0xFF, LINK_SYNC0 };  // 長さが不正なフレームと、余分な同期
  if (feedAll(p, noise, sizeof(noise))) return false;
  if (!feedAll(p, buf.data(), len) || memcmp(p.buf + LINK_HEADER, &f, sizeof(f)) != 0) return false;
  buf[LINK_HEADER] ^= 1;
  if (feedAll(p, buf.data(), len) || p.crcErrors != 1) return false;
  const Request request = { 5, TIMEBASE_DEFAULT, CHANNELS_BOTH };
  const size_t requestLen = linkBuild(buf.data(), LINK_REQUEST, &request);
  return feedAll(p, buf.data(), requestLen) && memcmp(p.buf + LINK_HEADER, &request, sizeof(request)) == 0;  // 壊れたフレームの次は、また受け取れる
}

void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  selfTestOk = waveTest() && linkTest();
  Serial.println(selfTestOk ? "Self test OK" : "SELF TEST FAILED");
  roleSetup();
}

void loop() {
  roleLoop();
}
