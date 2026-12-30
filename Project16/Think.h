// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef THINK_H
#define THINK_H

// 思考タスク（親と子で共通）。コア0 だけを使い、通信、審判、Web はコア1 の loop() で行う

#include "Settings.h"
#include "Ai.h"

static QueueHandle_t jobQueue = nullptr;    // 長さ1。考えている間に次の依頼が来たら、古い方を打ち切る
static QueueHandle_t replyQueue = nullptr;  // 思考タスクから loop() へ

static TaskHandle_t thinkHandle = nullptr;

static uint32_t thinkStartMs = 0;
static uint32_t thinkLimitMs = 0;

static bool withinTime() {
  static uint32_t yieldMs = 0;
  if (millis() - yieldMs >= THINK_YIELD_MS) {
    vTaskDelay(2);
    yieldMs = millis();
  }
  return millis() - thinkStartMs < thinkLimitMs && uxQueueMessagesWaiting(jobQueue) == 0;
}

static void thinkTask(void*) {
  static Job job;
  while (true) {
    xQueueReceive(jobQueue, &job, portMAX_DELAY);
    thinkStartMs = millis();
    thinkLimitMs = job.thinkMs;
    const Reply reply = think(job, withinTime);
    if (uxQueueMessagesWaiting(jobQueue) == 0) xQueueOverwrite(replyQueue, &reply);
  }
}

static bool thinkBegin() {
  randomState = esp_random() | 1;
  // 子には PSRAM が無いので、親も内蔵 RAM を使って条件をそろえる
  table = (TableEntry*)heap_caps_malloc(TABLE_ENTRIES * sizeof(TableEntry), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  jobQueue = xQueueCreate(1, sizeof(Job));
  replyQueue = xQueueCreate(1, sizeof(Reply));
  return table && jobQueue && replyQueue && xTaskCreatePinnedToCore(thinkTask, "think", THINK_STACK, nullptr, 1, &thinkHandle, 0) == pdPASS;
}

// 実機での余裕の確認用に、内蔵 RAM の空きと、思考タスクのスタックの最少の残りを出す
static void printMemory() {
  Serial.printf(" heap=%u stack=%u%s\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                (unsigned)uxTaskGetStackHighWaterMark(thinkHandle), selfTestOk ? "" : " SELF TEST FAILED");
}

#endif  // THINK_H
