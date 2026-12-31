// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MASTER_H
#define MASTER_H

// 親（ESP32-S3）：審判、Web 画面、自分の思考

#include "Settings.h"
#include "Link.h"
#include "Think.h"
#include "Match.h"
#include "Kifu.h"
#include "KomaSound.h"
#include "Web.h"

static HardwareSerial& childUart = Serial1;
static LinkParser childParser;

static void sendJob(Kind kind, const Job& job) {
  if (kind == KIND_S3) {
    xQueueOverwrite(jobQueue, &job);
  } else {
    linkSend(childUart, LINK_JOB, &job);
  }
}

static void repliesPoll() {
  static unsigned long pingMs = 0, pongMs = 0, pollMs = 0;
  if (millis() - pollMs >= PING_INTERVAL_MS) pongMs = millis();  // 遅い Web の相手を待って loop() が止まった間は、切断に数えない
  pollMs = millis();

  Reply reply;
  while (linkPoll(childUart, childParser)) {
    if (childParser.buf[2] == LINK_REPLY) {
      memcpy(&reply, childParser.buf + LINK_HEADER, sizeof(reply));
      matchReply(KIND_ESP32, reply);
    } else if (childParser.buf[2] == LINK_PONG) {
      pongMs = millis();
      if (!childConnected) Serial.println("ESP32 connected");
      childConnected = true;
    }
  }
  if (millis() - pingMs >= PING_INTERVAL_MS) {
    pingMs = millis();
    linkSend(childUart, LINK_PING);
  }
  // 終局で棋譜を書いた時間は数えないように、最初に読んだ時刻と比べる（pongMs の方が新しければ負）
  if (childConnected && (long)(pollMs - pongMs) >= (long)PONG_TIMEOUT_MS) {
    childConnected = false;
    Serial.println("ESP32 disconnected (no reply)");
  }
  if (xQueueReceive(replyQueue, &reply, 0) == pdTRUE) matchReply(KIND_S3, reply);
}

static void roleSetup() {
  // WS2812 はリセットしても最後の色を保つので、前に書き込んだ Project4 の点灯が残らないように消す
  rgbLedWrite(RGB_LED_PIN, 0, 0, 0);
  pinMode(PLAY_LED_PIN, OUTPUT);
  digitalWrite(PLAY_LED_PIN, HIGH);
  pinMode(WIFI_LED_PIN, OUTPUT);
  digitalWrite(WIFI_LED_PIN, HIGH);

  linkBegin(childUart, CHILD_RX_PIN, CHILD_TX_PIN);
  gameInit(game);
  // 親だけが再起動したとき、子に残っている前回の返事や、開いたままの画面の番号と重ならないようにする
  seq = esp_random();
  revision = esp_random() >> 1;
  kifuBegin();
  soundBegin();
  webBegin();
}

static void roleLoop() {
  repliesPoll();
  matchPoll(millis());

  static Phase lastPhase = PHASE_READY;
  if (phase != lastPhase) {
    lastPhase = phase;
    static const char* const NAMES[] = { "ready", "playing", "paused", "over" };
    Serial.printf("match: %s %s | moves=%d crcErr=%u", NAMES[phase], message, game.count, (unsigned)childParser.crcErrors);
    printMemory();
  }
  webPoll();
  delay(1);
}

#endif  // MASTER_H
