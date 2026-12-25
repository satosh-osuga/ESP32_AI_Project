// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WORKER_H
#define WORKER_H

// 子（ESP32-WROOM-32）：親から受けた盤面の、次の手を返すだけ

#include <atomic>
#include "Settings.h"
#include "Link.h"
#include "Think.h"

static LinkParser parser;
static std::atomic<uint32_t> replyCount{ 0 };
static std::atomic<uint32_t> playoutCount{ 0 };

static void deliver(const Reply& reply) {
  linkSend(Serial2, LINK_REPLY, &reply);
  replyCount++;
  playoutCount += reply.playouts;
}

static void roleSetup() {
  linkBegin(Serial2, LINK_RX_PIN, LINK_TX_PIN);
  Serial.println(thinkBegin() ? "Worker ready" : "Memory init failed");
}

static void roleLoop() {
  while (linkPoll(Serial2, parser)) {
    if (parser.buf[2] == LINK_PING) {
      linkSend(Serial2, LINK_PONG);
    } else if (parser.buf[2] == LINK_JOB) {
      Job job;
      memcpy(&job, parser.buf + LINK_HEADER, sizeof(job));
      xQueueOverwrite(jobQueue, &job);
    }
  }

  static unsigned long reportMs = 0;
  if (millis() - reportMs >= REPORT_INTERVAL_MS) {
    reportMs = millis();
    const uint32_t replies = replyCount.exchange(0);
    const uint32_t playouts = playoutCount.exchange(0);
    Serial.printf("moves=%u playouts=%u crcErr=%u%s\n", (unsigned)replies, (unsigned)(replies ? playouts / replies : 0),
                  (unsigned)parser.crcErrors, selfTestOk ? "" : " SELF TEST FAILED");
  }
  delay(1);
}

#endif  // WORKER_H
