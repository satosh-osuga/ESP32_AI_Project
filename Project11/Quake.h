// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef QUAKE_H
#define QUAKE_H

// 地震情報を P2P地震情報 JSON API v2（https://www.p2pquake.net/ 、APIキー不要）から取得する。発表元は気象庁。
// 取得は別タスク（FetchTask.h）で行い、loop() とは quakeMutex で守った変数で受け渡す。
// シリアルには、新しい地震の情報と取得の失敗だけを出す。

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <time.h>
#include "QuakeParser.h"
#include "QuakeTracker.h"
#include "Settings.h"

static SemaphoreHandle_t quakeMutex = nullptr;
static QuakeHistory quakeHistory;                   // 受け取った報（quakeMutex で守る）
static volatile bool quakeBusy = false;             // 取得を頼んでから、終わるまで
static volatile bool quakeLimited = false;          // 最後の取得が、回数の制限（429）で断られた
static volatile unsigned long quakeIntervalMs = 0;  // 次の取得までの間隔（前回の開始から。起動後の最初はすぐ）
static unsigned long quakeStartMs = 0;              // 最後に取得を頼んだ時刻

// 発生時刻を、日本時間の年月日と時刻にする
static struct tm quakeLocalTime(const Quake& q) {
  const time_t t = (time_t)(q.time + JST_OFFSET);
  struct tm out;
  gmtime_r(&t, &out);
  return out;
}

static void printQuake(const char* title, const Quake& q) {
  const struct tm t = quakeLocalTime(q);
  Serial.printf("%s %04d/%02d/%02d %02d:%02d %s M%.1f depth=%d scale=%d tsunami=%s\n", title, t.tm_year + 1900, t.tm_mon + 1,
                t.tm_mday, t.tm_hour, t.tm_min, q.name[0] ? q.name : "(unknown)", q.magnitude, q.depth, q.scale,
                TSUNAMI_NAMES[q.tsunami]);
}

// ---------- 取得（別タスク） ----------
// 応答を読みながら parser に渡す。戻り値は HTTP の状態（接続できなければ負）
static int fetchQuakes(QuakeParser& parser) {
  static char buffer[1024];
  char url[80];
  snprintf(url, sizeof(url), "https://api.p2pquake.net/v2/history?codes=551&limit=%d", QUAKE_FETCH_LIMIT);
  const unsigned long startMs = millis();

  NetworkClientSecure client;
  client.useBuiltinCACertBundle();  // 天気と同じく、サーバーの証明書とホスト名を検証する
  client.setHandshakeTimeout(QUAKE_TIMEOUT_MS / 1000);
  HTTPClient http;
  http.useHTTP10(true);  // チャンク形式の応答を避け、本文をそのまま読む
  http.setReuse(false);
  http.setConnectTimeout(QUAKE_TIMEOUT_MS);
  http.setTimeout(QUAKE_TIMEOUT_MS);
  if (!http.begin(client, url)) return -1;
  const int status = http.GET();
  if (status == HTTP_CODE_OK) {
    unsigned long dataMs = millis();  // 最後にデータが届いた時刻
    while (millis() - startMs < QUAKE_FETCH_MAX_MS && millis() - dataMs < (unsigned long)QUAKE_TIMEOUT_MS) {
      if (client.available() > 0) {
        const int n = client.read((uint8_t*)buffer, sizeof(buffer));
        if (n <= 0 || !parser.feed(buffer, n)) break;
        dataMs = millis();
      } else if (!client.connected()) {
        break;
      } else {
        delay(5);
      }
    }
  }
  client.stop();  // 残りを読まずに閉じる
  http.end();
  return status;
}

// 新しい報を加えて、その地震の情報をシリアルに出す。first（起動後の最初）なら、一番新しい地震だけを出す
static void storeQuakes(const QuakeParser& parser, bool first) {
  static Quake quakes[QUAKE_HISTORY_MAX];
  static bool added[QUAKE_FETCH_LIMIT];
  xSemaphoreTake(quakeMutex, portMAX_DELAY);
  for (int i = parser.count - 1; i >= 0; i--) added[i] = quakeHistory.add(parser.reports[i]);  // 古い順に加える
  const int count = quakeHistory.quakes(quakes);
  xSemaphoreGive(quakeMutex);

  const int newest = newestQuake(quakes, count, false);
  for (int i = 0; i < count; i++) {
    bool changed = false;
    for (int k = 0; k < parser.count; k++) changed = changed || (added[k] && parser.reports[k].time == quakes[i].time);
    if (changed && (!first || i == newest)) printQuake("Quake:", quakes[i]);
  }
}

// 1回分の取得。次の取得までの間隔も決める
static void runQuakeFetch() {
  static QuakeParser parser;
  static char knownId[sizeof(QuakeReport::id)] = "";  // この報までは、取りこぼさずに読んだ
  static int failures = 0;                            // 続けて失敗した回数
  static bool first = true;

  parser.begin(knownId);
  const int status = fetchQuakes(parser);
  const bool ok = status == HTTP_CODE_OK && (parser.complete() || parser.count > 0);
  if (ok) {
    failures = 0;
    if (!parser.complete()) Serial.printf("Quake: response cut off after %d reports\n", parser.count);
  } else {
    failures++;
    if (status != HTTP_CODE_OK) Serial.printf("Quake: fetch failed (%d)\n", status);
    else Serial.println(parser.failed() ? "Quake: unexpected response" : "Quake: response cut off");
  }
  if (ok && parser.count > 0) {
    storeQuakes(parser, first);
    first = false;
    // 途中で切れたら、次も同じ所まで読み直す。ただし、自動表示の対象より十分に古い報まで読めていれば、残りは要らない
    const bool enough = parser.complete() || time(nullptr) - parser.reports[parser.count - 1].time > QUAKE_MAX_AGE_S * 2;
    if (enough) strlcpy(knownId, parser.reports[0].id, sizeof(knownId));
  }
  quakeLimited = status == HTTP_CODE_TOO_MANY_REQUESTS;
  if (ok) quakeIntervalMs = QUAKE_INTERVAL_MS;
  else quakeIntervalMs = quakeLimited || failures > 1 ? QUAKE_RETRY_LONG_MS : QUAKE_RETRY_MS;
  quakeBusy = false;
}

// ---------- loop() から使う関数 ----------
// 次の取得までの時間（ミリ秒）。取得する時刻になっていれば 0
static unsigned long quakeFetchIn() {
  const unsigned long elapsed = millis() - quakeStartMs, interval = quakeIntervalMs;
  return elapsed >= interval ? 0 : interval - elapsed;
}

// WiFi につながり直したとき。切れたための失敗で延びた間隔を、元に戻す
static void quakeNetworkReady() {
  if (!quakeLimited && quakeIntervalMs > QUAKE_INTERVAL_MS) quakeIntervalMs = QUAKE_INTERVAL_MS;
}

// 受け取った地震の一覧を写す。out は QUAKE_HISTORY_MAX 個ぶん。戻り値は地震の数
static int copyQuakes(Quake* out) {
  if (quakeMutex == nullptr) return 0;
  xSemaphoreTake(quakeMutex, portMAX_DELAY);
  const int count = quakeHistory.quakes(out);
  xSemaphoreGive(quakeMutex);
  return count;
}

#endif  // QUAKE_H
