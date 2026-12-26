// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WORKER_H
#define WORKER_H

// 子（ESP32-WROOM-32）：親から受けたジョブを計算して返す。先につないだ子の分は中継する。
// 何枚目でもプログラムは同じ（上流は Serial2、下流は Serial1）

#include <atomic>
#include "Settings.h"
#include "Mandel.h"
#include "Link.h"

static LinkParser upParser, downParser;
static uint32_t relayed = 0;
static std::atomic<uint32_t> tilesDone{ 0 };

static void deliver(const Result& result) {
  linkSend(Serial2, LINK_RESULT, 0, &result);
  tilesDone++;
}

static void roleSetup() {
  linkBegin(Serial2, LINK_RX_PIN, LINK_TX_PIN);
  linkBegin(Serial1, DOWN_RX_PIN, DOWN_TX_PIN);
  computeBegin();
  Serial.println("Worker ready");
}

static bool relay(HardwareSerial& to, LinkParser& p, bool down) {
  const size_t len = linkRelay(p.buf, down);
  if (len == 0) return false;
  to.write(p.buf, len);
  relayed++;
  return true;
}

static void roleLoop() {
  while (linkPoll(Serial2, upParser)) {
    if (relay(Serial1, upParser, true)) continue;
    if (upParser.buf[2] == LINK_PING) {
      linkSend(Serial2, LINK_PONG, 0);
    } else if (upParser.buf[2] == LINK_JOB) {
      Job job;
      memcpy(&job, upParser.buf + LINK_HEADER, sizeof(job));
      currentFrame = job.frame;  // 前のフレームの残りは、計算タスクが捨てる
      if (xQueueSend(jobQueue, &job, 0) != pdTRUE) Serial.println("Job queue full");
    }
  }
  while (linkPoll(Serial1, downParser)) relay(Serial2, downParser, false);

  static unsigned long reportMs = 0;
  if (millis() - reportMs >= REPORT_INTERVAL_MS) {
    reportMs = millis();
    Serial.printf("tiles=%u relay=%u crcErr up=%u down=%u%s\n", (unsigned)tilesDone.load(), (unsigned)relayed,
                  (unsigned)upParser.crcErrors, (unsigned)downParser.crcErrors, selfTestOk ? "" : " SELF TEST FAILED");
  }
  delay(1);
}

#endif  // WORKER_H
