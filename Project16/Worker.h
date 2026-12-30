// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WORKER_H
#define WORKER_H

// 子（ESP32-WROOM-32）：親から受けた指し手の列を再現して、次の手を返すだけ

#include "Settings.h"
#include "Link.h"
#include "Think.h"

static LinkParser parser;

static void roleSetup() {
  linkBegin(Serial2, LINK_RX_PIN, LINK_TX_PIN);
  Serial.println("Worker ready");
}

static void roleLoop() {
  static Job job;
  while (linkPoll(Serial2, parser)) {
    if (parser.buf[2] == LINK_PING) {
      linkSend(Serial2, LINK_PONG);
    } else if (parser.buf[2] == LINK_JOB) {
      memcpy(&job, parser.buf + LINK_HEADER, sizeof(job));
      xQueueOverwrite(jobQueue, &job);
    }
  }

  static uint32_t replies = 0;
  static Reply reply;
  if (xQueueReceive(replyQueue, &reply, 0) == pdTRUE) {
    linkSend(Serial2, LINK_REPLY, &reply);
    replies++;
  }

  static unsigned long reportMs = 0;
  if (millis() - reportMs >= REPORT_INTERVAL_MS) {
    reportMs = millis();
    Serial.printf("replies=%u depth=%u nodes=%u crcErr=%u", (unsigned)replies, reply.depth, (unsigned)reply.nodes, (unsigned)parser.crcErrors);
    printMemory();
  }
  delay(1);
}

#endif  // WORKER_H
