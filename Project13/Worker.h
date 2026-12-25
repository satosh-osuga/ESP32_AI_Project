// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WORKER_H
#define WORKER_H

// 子（ESP32-WROOM-32）：親から受けたジョブを計算して返すだけ

#include <atomic>
#include "Settings.h"
#include "Mandel.h"
#include "Link.h"

static LinkParser parser;
static std::atomic<uint32_t> tilesDone{ 0 };

static void deliver(const Result& result) {
  linkSend(Serial2, LINK_RESULT, &result);
  tilesDone++;
}

static void roleSetup() {
  linkBegin(Serial2, LINK_RX_PIN, LINK_TX_PIN);
  computeBegin();
  Serial.println("Worker ready");
}

static void roleLoop() {
  while (linkPoll(Serial2, parser)) {
    if (parser.buf[2] == LINK_PING) {
      linkSend(Serial2, LINK_PONG);
    } else if (parser.buf[2] == LINK_JOB) {
      Job job;
      memcpy(&job, parser.buf + LINK_HEADER, sizeof(job));
      currentFrame = job.frame;  // 前のフレームの残りは、計算タスクが捨てる
      if (xQueueSend(jobQueue, &job, 0) != pdTRUE) Serial.println("Job queue full");
    }
  }

  static unsigned long reportMs = 0;
  if (millis() - reportMs >= REPORT_INTERVAL_MS) {
    reportMs = millis();
    Serial.printf("tiles=%u crcErr=%u%s\n", (unsigned)tilesDone.load(), (unsigned)parser.crcErrors,
                  selfTestOk ? "" : " SELF TEST FAILED");
  }
  delay(1);
}

#endif  // WORKER_H
