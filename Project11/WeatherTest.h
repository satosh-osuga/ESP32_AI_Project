// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_TEST_H
#define WEATHER_TEST_H

// 動作確認用：天気アイコンの全種類を、一定時間ごとに順に表示する（シリアルの weather test）。
// 表示だけを差し替える。取得した天気や、保存してある天気は変えない。

#include <Arduino.h>
#include "Settings.h"

struct WeatherSample {
  const char* name;
  int code;  // 天気コード
  int pop;   // 降水確率（仮の値）
  int high, low;  // 最高気温と最低気温（仮の値）
};
static const WeatherSample WEATHER_SAMPLES[] = {
  { "晴れ", 0, 0, 35, 24 },
  { "晴れ時々くもり", 2, 20, 18, 9 },
  { "くもり", 3, 40, 8, 0 },
  { "霧", 45, 10, 5, -1 },
  { "雨", 63, 90, 12, 10 },
  { "雪", 73, 80, -10, -12 },
  { "雷雨", 95, 100, 31, 25 },
};
static const int WEATHER_SAMPLE_COUNT = sizeof(WEATHER_SAMPLES) / sizeof(WEATHER_SAMPLES[0]);

static int weatherTestIndex = -1;          // 表示している種類。-1 なら、テストしていない
static unsigned long weatherTestMs = 0;    // 表示し始めた時刻

static bool weatherTesting() { return weatherTestIndex >= 0; }

static void weatherTestShow(int index) {
  weatherTestIndex = index;
  weatherTestMs = millis();
  const WeatherSample& s = WEATHER_SAMPLES[index];
  Serial.printf("Weather test: %s code=%d pop=%d temp=%d/%d\n", s.name, s.code, s.pop, s.high, s.low);
}

static void weatherTestStart() { weatherTestShow(0); }

// テストを終える。テスト中でなければ false
static bool weatherTestStop() {
  if (!weatherTesting()) return false;
  weatherTestIndex = -1;
  Serial.println("Weather test: end");
  return true;
}

// 一定時間ごとに次の種類へ切り替える。loop() から呼ぶ
static void weatherTestUpdate() {
  if (weatherTesting() && millis() - weatherTestMs >= WEATHER_TEST_MS) weatherTestShow((weatherTestIndex + 1) % WEATHER_SAMPLE_COUNT);
}

#endif  // WEATHER_TEST_H
