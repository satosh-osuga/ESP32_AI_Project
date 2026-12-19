// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SLEEP_STORE_H
#define SLEEP_STORE_H

// 起動した直後に、時刻と天気を表示するための記録。
// RTC メモリ（時刻の同期と天気）：使うのは、ディープスリープからの復帰のときだけ。電源投入・リセット・書き込みの後は消す。
// NVS（天気だけ）：電源投入・リセットの後に使う。時計が合うまでは古さが分からないので、表示するのは時刻の同期の後になる。
// 書いている途中でスリープに入った場合などに備えて、壊れていないかを確かめてから使う。
// ESP32-S3 の RTC メモリは、ディープスリープ中も電源が切れない（電源の設定は要らない）。

#include <Preferences.h>
#include <esp_attr.h>
#include <esp_system.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include "Settings.h"

// 最後に NTP で時刻を合わせた時刻（UNIX 時間の秒）
struct SavedSync {
  uint32_t time;   // 0 なら、まだ無い
  uint32_t check;  // time の全ビットを反転した値
};

static const int TEMPERATURE_NONE = -128;  // 気温の値無し（0 や -1 は、実際の気温にある）

// 1地点分の、最後に取得できた天気
struct SavedPlace {
  char name[40];              // 地点名
  float latitude, longitude;  // 地点の位置
  uint32_t time;              // 取得した時刻（UNIX 時間の秒）。0 なら、まだ無い
  int32_t date;               // 1件目（今日）の日付（yyyymmdd）
  int8_t code[2], pop[2];     // 今日と明日の、天気コードと降水確率（-1 なら値無し）
  int8_t high[2], low[2];     // 今日と明日の、最高気温と最低気温（TEMPERATURE_NONE なら値無し）
};

// 全地点の天気
struct SavedWeather {
  uint32_t format;  // SAVED_WEATHER_FORMAT
  SavedPlace places[PLACE_MAX];
  uint32_t check;   // ここまでの内容から計算した値
};
static const uint32_t SAVED_WEATHER_FORMAT = 0x57540003;  // 記録の形の番号。SavedWeather の形を変えたら、変える

RTC_DATA_ATTR static SavedSync savedSync;
RTC_DATA_ATTR static SavedWeather savedWeather;

static const int SAVED_BACK_S = 60;  // 時計の補正で、記録した時刻が未来になっても、この秒数までは経過 0 とみなす

// 起動の最初に呼ぶ
static void sleepStoreBegin() {
  if (esp_reset_reason() == ESP_RST_DEEPSLEEP) return;
  memset(&savedSync, 0, sizeof(savedSync));
  memset(&savedWeather, 0, sizeof(savedWeather));
}

// 記録した時刻 since から now までの秒数。記録が無い、limit 秒以上たっている、未来の時刻のときは -1
static int savedAge(time_t now, uint32_t since, uint32_t limit) {
  const int64_t age = (int64_t)now - (int64_t)since;
  if (since == 0 || age < -SAVED_BACK_S || age >= (int64_t)limit) return -1;
  return age > 0 ? (int)age : 0;
}

static void saveSync(time_t now) {
  savedSync.time = (uint32_t)now;
  savedSync.check = ~savedSync.time;
}

// 最後に時刻を合わせた時刻。記録が無いか、壊れていれば 0
static uint32_t loadSync() { return savedSync.check == ~savedSync.time ? savedSync.time : 0; }

static uint32_t savedWeatherCheck(const SavedWeather& w) {
  const uint8_t* p = (const uint8_t*)&w;
  uint32_t hash = 2166136261u;  // FNV-1a
  for (size_t i = 0; i < offsetof(SavedWeather, check); i++) hash = (hash ^ p[i]) * 16777619u;
  return hash;
}

// format と check 以外を入れた w を記録する
static void saveWeather(SavedWeather& w) {
  w.format = SAVED_WEATHER_FORMAT;
  w.check = savedWeatherCheck(w);
  savedWeather = w;
}

static bool savedWeatherValid(const SavedWeather& w) { return w.format == SAVED_WEATHER_FORMAT && w.check == savedWeatherCheck(w); }

// saveWeather で記録した w を、NVS にも保存する
static void storeWeather(const SavedWeather& w) {
  Preferences prefs;
  bool ok = prefs.begin("weather", false);
  if (ok) {
    ok = prefs.putBytes("data", &w, sizeof(w)) == sizeof(w);
    prefs.end();
  }
  if (!ok) Serial.println("Weather: failed to save to NVS");
}

// 記録した天気を out に入れる。RTC メモリの記録を優先し、無ければ NVS から読む。どちらも無いか、壊れていれば false
static bool loadWeather(SavedWeather& out) {
  out = savedWeather;
  if (savedWeatherValid(out)) return true;
  Preferences prefs;
  if (!prefs.begin("weather", true)) return false;
  const bool ok = prefs.isKey("data") && prefs.getBytesLength("data") == sizeof(out) &&
                  prefs.getBytes("data", &out, sizeof(out)) == sizeof(out);
  prefs.end();
  return ok && savedWeatherValid(out);
}

// 記録の中から、この地点の天気を探す。無ければ nullptr（地点ファイルを書き換えると番号が変わるので、名前と位置で判断する）
static const SavedPlace* findSavedPlace(const SavedWeather& w, const char* name, float latitude, float longitude) {
  for (const SavedPlace& p : w.places) {
    if (p.time != 0 && strncmp(p.name, name, sizeof(p.name)) == 0 && p.latitude == latitude && p.longitude == longitude) return &p;
  }
  return nullptr;
}

#endif  // SLEEP_STORE_H
