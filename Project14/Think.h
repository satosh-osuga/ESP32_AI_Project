// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef THINK_H
#define THINK_H

// 思考タスク（親と子で共通）。コア0 だけを使い、通信と画面はコア1 の loop() で行う

#include "Settings.h"
#include "Ai.h"

static QueueHandle_t jobQueue = nullptr;  // 長さ1。考える前に次の盤面が来たら、古い方を置き換える

static void deliver(const Reply& reply);  // 思考タスクから呼ばれる。親と子でそれぞれ定義する

static uint32_t thinkStartMs = 0;

static bool withinTime(uint32_t) {
  return millis() - thinkStartMs < THINK_MS && uxQueueMessagesWaiting(jobQueue) == 0;
}

// 持ち時間の後は次の盤面を待つので、その間にコア0 の IDLE が動く（タスクウォッチドッグの対策を兼ねる）
static void thinkTask(void*) {
  Job job;
  while (true) {
    xQueueReceive(jobQueue, &job, portMAX_DELAY);
    thinkStartMs = millis();
    const Reply reply = think(job, withinTime);
    if (uxQueueMessagesWaiting(jobQueue) == 0) deliver(reply);  // 次の盤面が来ていたら、途中の手は捨てる
  }
}

static bool thinkBegin() {
  randomState = esp_random() | 1;
  jobQueue = xQueueCreate(1, sizeof(Job));
  return jobQueue && xTaskCreatePinnedToCore(thinkTask, "think", 8192, nullptr, 1, nullptr, 0) == pdPASS;
}

#endif  // THINK_H
