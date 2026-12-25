// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MANDEL_H
#define MANDEL_H

// マンデルブロ集合の計算と、2つのコアで動かす計算タスク（親と子で共通）

#include <Arduino.h>

const int IMAGE_WIDTH = 536;
const int IMAGE_HEIGHT = 216;
const int TILE_ROWS = 4;
const int TILE_PIXELS = IMAGE_WIDTH * TILE_ROWS;
const int TILE_COUNT = IMAGE_HEIGHT / TILE_ROWS;
const int CORES = 2;
const int PREFETCH = CORES + 1;  // 計算役に先渡しするジョブの数（計算中の分を含む）

// 座標と間隔は固定小数点 Q4.28。そのまま UART で送る（どちらのチップもリトルエンディアン）
struct __attribute__((packed)) Job {
  uint32_t frame;
  uint16_t tile;
  uint16_t maxIter;
  int32_t x0, y0;  // タイルの左上。y は下に行くほど小さくなる
  int32_t step;
};

struct __attribute__((packed)) Result {
  uint32_t frame;
  uint16_t tile;
  uint8_t pixels[TILE_PIXELS];
};

// 0 = 集合の内側、それ以外は 1 + 反復回数 % 255。
// |z| <= 2 から1回進んだ各成分は 4+|c| 以下なので、|cx| と |cy| が 4 未満なら Q4.28（±8）に収まる。
// 2乗の和は、int64 の Q8.56（±128）のまま比べる（表示範囲での最大は 90 程度）
__attribute__((always_inline)) static inline uint8_t mandelBody(int32_t cx, int32_t cy, int maxIter) {
  int32_t x = 0, y = 0;
  for (int n = 0; n < maxIter; n++) {
    const int64_t x2 = (int64_t)x * x;
    const int64_t y2 = (int64_t)y * y;
    if (x2 + y2 > (4LL << 56)) return 1 + n % 255;
    y = (int32_t)(((int64_t)x * y) >> 27) + cy;  // 2xy
    x = (int32_t)((x2 - y2) >> 28) + cx;
  }
  return 0;
}

__attribute__((optimize("O2"))) static uint8_t mandelPixel(int32_t cx, int32_t cy, int maxIter) {
  return mandelBody(cx, cy, maxIter);
}

#if CONFIG_IDF_TARGET_ESP32S3
// S3 は命令キャッシュが2コア共用で、両コアが同じ関数を実行すると遅くなる（1反復 34 → 48 サイクル。IRAM でも 41〜48）。
// コア1 だけ IRAM の別のコピーを使うと、両方 35 サイクルになる。キャッシュがコアごとにある ESP32 では、IRAM は逆に遅い
__attribute__((optimize("O2"), noinline, no_icf)) static uint8_t IRAM_ATTR mandelPixelIram(int32_t cx, int32_t cy, int maxIter) {
  return mandelBody(cx, cy, maxIter);
}
#endif

static volatile uint32_t currentFrame = 0;  // これと違うフレームの計算は、途中でやめる
static QueueHandle_t jobQueue = nullptr;

static void deliver(const Result& result);  // 計算タスクから呼ばれる。親と子でそれぞれ定義する

static void computeTask(void*) {
  static const uint32_t YIELD_MS = 200;
#if CONFIG_IDF_TARGET_ESP32S3
  const auto pixel = xPortGetCoreID() == 1 ? mandelPixelIram : mandelPixel;
#else
  const auto pixel = mandelPixel;
#endif
  Job job;
  Result result;
  uint32_t yieldMs = millis();
  while (true) {
    xQueueReceive(jobQueue, &job, portMAX_DELAY);
    int row = 0;
    for (; row < TILE_ROWS && job.frame == currentFrame; row++) {
      uint8_t* out = result.pixels + row * IMAGE_WIDTH;
      const int32_t cy = job.y0 - row * job.step;
      for (int i = 0; i < IMAGE_WIDTH; i++) out[i] = pixel(job.x0 + i * job.step, cy, job.maxIter);
      // ジョブが途切れないときも IDLE を動かす（タスクウォッチドッグの対策）
      if (millis() - yieldMs >= YIELD_MS) {
        vTaskDelay(1);
        yieldMs = millis();
      }
    }
    if (row < TILE_ROWS) continue;
    result.frame = job.frame;
    result.tile = job.tile;
    deliver(result);
  }
}

// 計算タスクは優先度 1。loop()（通信と画面）は、計算より優先するために 2 に上げる
static void computeBegin() {
  jobQueue = xQueueCreate(PREFETCH * 2, sizeof(Job));  // 中止したフレームの残りがあっても、次の分が入る大きさ
  vTaskPrioritySet(nullptr, 2);
  for (int core = 0; core < CORES; core++) {
    xTaskCreatePinnedToCore(computeTask, "compute", 8192, nullptr, 1, nullptr, core);
  }
}

#endif  // MANDEL_H
