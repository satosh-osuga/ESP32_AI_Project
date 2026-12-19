// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_H
#define WEATHER_H

// 今日と明日の天気を Open-Meteo（https://open-meteo.com/ 、APIキー不要）から取得する。
// 取得は別タスク（FetchTask.h）で行い、loop() とは weatherMutex で守った変数で受け渡す。
// 最後に取得できた天気は RTC メモリにも記録し（SleepStore.h）、スリープから復帰した直後は、取り直すまでそれを表示する。
// 送るのは地点の緯度・経度だけ（User-Agent はライブラリの既定値のまま）。シリアルには成否・地点名・コード・確率だけを出す。

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <time.h>
#include "Net.h"
#include "Places.h"
#include "Settings.h"
#include "SleepStore.h"

static const int WEATHER_DAYS = 2;  // 取得する日数（0: 今日、1: 明日）

struct DayWeather {
  int code = -1;  // WMO の天気コード（-1 なら値無し）
  int pop = -1;   // 降水確率 %（-1 なら値無し）
};

struct WeatherData {
  int location = -1;              // 地点の番号（-1 ならデータ無し）
  int date = 0;                   // 1件目（今日）の日付（yyyymmdd）
  DayWeather days[WEATHER_DAYS];  // 今日、明日
  unsigned long ms = 0;           // 取得した時刻（millis）
  uint32_t savedTime = 0;         // スリープ前の記録から戻したときの、取得した時刻（UNIX 時間の秒）。0 なら ms を使う
};

// ---------- タスク間で共有する変数（weatherMutex で守る） ----------
static SemaphoreHandle_t weatherMutex = nullptr;
static WeatherData weatherData;                         // 最後に取得できた天気
static int selectedLocation = 0;                        // 選んでいる地点（地点の表の番号）
static int requestedLocation = -1;                      // 最後に取得を頼んだ地点
static bool fetchBusy = false;                          // 取得中
static bool fetchFailed = false;                        // 最後の取得が失敗した
static unsigned long fetchEndMs = 0;                    // 最後の取得が終わった時刻

// 今日の日付（yyyymmdd）
static int todayNumber() {
  const time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

// ---------- 応答の解析 ----------
// 翌日の日付（どちらも yyyymmdd）。月末・年末・うるう年も正しく繰り上げる
static int nextDate(int date) {
  static const int DAYS[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  int y = date / 10000, m = date / 100 % 100, d = date % 100;
  if (m < 1 || m > 12) return 0;
  const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if (++d > DAYS[m - 1] + (m == 2 && leap ? 1 : 0)) {
    d = 1;
    if (++m > 12) {
      m = 1;
      y++;
    }
  }
  return y * 10000 + m * 100 + d;
}

// "daily" の中の、キー名 key の配列の index 番目（0 から）の値を探す。無ければ nullptr
static const char* arrayValue(const char* daily, const char* key, int index) {
  char pattern[48];
  snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  const char* p = strstr(daily, pattern);
  if (p == nullptr) return nullptr;
  p += strlen(pattern);
  while (*p == ' ') p++;
  if (*p++ != ':') return nullptr;
  while (*p == ' ') p++;
  if (*p++ != '[') return nullptr;
  for (; index > 0; index--) {
    while (*p != ',' && *p != ']' && *p != '\0') p++;
    if (*p++ != ',') return nullptr;  // 要素が足りない
  }
  while (*p == ' ') p++;
  return p;
}

// 配列の index 番目の数値を 0〜maxValue の整数で読む。null なら -1 にする。それ以外のおかしな値なら false
static bool readNumber(const char* daily, const char* key, int index, int maxValue, int& out) {
  const char* p = arrayValue(daily, key, index);
  if (p == nullptr) return false;
  if (strncmp(p, "null", 4) == 0) {
    out = -1;
    return true;
  }
  if (*p < '0' || *p > '9') return false;
  char* end = nullptr;
  const double value = strtod(p, &end);
  while (*end == ' ') end++;
  if ((*end != ',' && *end != ']') || !(value >= 0 && value <= maxValue)) return false;
  out = (int)lround(value);
  return true;
}

// 配列の index 番目の日付を yyyymmdd で読む。おかしければ 0
static int readDate(const char* daily, int index) {
  const char* p = arrayValue(daily, "time", index);
  int y, m, d;
  if (p == nullptr || sscanf(p, "\"%4d-%2d-%2d\"", &y, &m, &d) != 3) return 0;
  return y * 10000 + m * 100 + d;
}

// 応答（書き換える）から2日分の日付・天気コード・降水確率を取り出す
static bool parseWeather(char* body, WeatherData& out) {
  // "daily_units" にも同じキー名があるので、"daily" の { } の中だけを見る
  char* daily = strstr(body, "\"daily\":");
  if (daily == nullptr) return false;
  daily += 8;
  while (*daily == ' ') daily++;
  if (*daily != '{') return false;
  char* end = strchr(daily, '}');
  if (end == nullptr) return false;  // 途中で切れている
  *end = '\0';

  out.date = readDate(daily, 0);  // 今日であることは、呼び出し側で確認する
  if (out.date == 0 || readDate(daily, 1) != nextDate(out.date)) return false;
  bool any = false;
  for (int i = 0; i < WEATHER_DAYS; i++) {
    DayWeather& day = out.days[i];
    if (!readNumber(daily, "weather_code", i, 99, day.code)) return false;
    if (!readNumber(daily, "precipitation_probability_max", i, 100, day.pop)) return false;
    if (day.code >= 0 || day.pop >= 0) any = true;
  }
  return any;  // 2日分とも、すべて null なら失敗とする
}

// ---------- 取得（別タスク） ----------
static bool fetchWeather(int location, WeatherData& out) {
  static char body[2048];  // 応答は 600 バイトほど
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&daily=weather_code,precipitation_probability_max&timezone=Asia%%2FTokyo&forecast_days=%d",
           places[location].latitude, places[location].longitude, WEATHER_DAYS);

  NetworkClientSecure client;
  client.useBuiltinCACertBundle();  // コア付属のルート証明書で、サーバーの証明書とホスト名を検証する（期限は、コアの設定により確認されない）
  client.setHandshakeTimeout(WEATHER_TIMEOUT_MS / 1000);
  HTTPClient http;
  http.useHTTP10(true);  // チャンク形式の応答を避け、本文をそのまま読む
  http.setReuse(false);
  http.setConnectTimeout(WEATHER_TIMEOUT_MS);
  http.setTimeout(WEATHER_TIMEOUT_MS);
  if (!http.begin(client, url)) return false;
  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    Serial.printf("Weather: HTTP status %d\n", status);
    http.end();
    return false;
  }

  size_t length = 0;
  const int size = http.getSize();  // 分からなければ -1（切断されるまで読む）
  const unsigned long startMs = millis();
  NetworkClient* stream = http.getStreamPtr();
  while (stream != nullptr && length < sizeof(body) - 1 && millis() - startMs < (unsigned long)WEATHER_TIMEOUT_MS) {
    if (size >= 0 && length >= (size_t)size) break;
    if (stream->available() > 0) {
      const int n = stream->read((uint8_t*)body + length, sizeof(body) - 1 - length);
      if (n <= 0) break;
      length += n;
    } else if (!stream->connected()) {
      break;
    } else {
      delay(10);
    }
  }
  body[length] = '\0';
  http.end();

  if (!parseWeather(body, out)) {
    Serial.println("Weather: unexpected response");
    return false;
  }
  if (out.date != todayNumber()) {  // 日付が変わる前後など
    Serial.println("Weather: date mismatch");
    return false;
  }
  out.location = location;
  return true;
}

// 取得した天気を、スリープからの復帰に備えて記録する
static void rememberWeather(const WeatherData& data) {
  static_assert(sizeof(SavedWeather::name) >= sizeof(Place::name) && WEATHER_DAYS == 2, "SavedWeather is too small");
  const Place& place = places[data.location];
  SavedWeather w;
  memset(&w, 0, sizeof(w));
  strlcpy(w.name, place.name, sizeof(w.name));
  w.latitude = place.latitude;
  w.longitude = place.longitude;
  w.time = (uint32_t)time(nullptr);
  w.date = data.date;
  for (int i = 0; i < WEATHER_DAYS; i++) {
    w.code[i] = data.days[i].code;
    w.pop[i] = data.days[i].pop;
  }
  saveWeather(w);
}

// 頼まれた地点の天気を取得する
static void runWeatherFetch() {
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const int location = requestedLocation;
  xSemaphoreGive(weatherMutex);

  WeatherData data;
  const bool ok = fetchWeather(location, data);

  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const bool stale = location != selectedLocation;  // 取得中に地点が変わったら、結果を捨てる
  data.ms = fetchEndMs = millis();
  if (ok && !stale) {
    weatherData = data;
    rememberWeather(data);
  }
  fetchFailed = !ok;
  fetchBusy = false;
  xSemaphoreGive(weatherMutex);

  if (ok) {
    Serial.printf("Weather: OK %s today code=%d pop=%d, tomorrow code=%d pop=%d%s\n", places[location].name,
                  data.days[0].code, data.days[0].pop, data.days[1].code, data.days[1].pop, stale ? " (discarded)" : "");
  } else {
    Serial.printf("Weather: failed %s\n", places[location].name);
  }
}

// ---------- loop() から使う関数 ----------
static String savedPlace;  // 保存してある地点名（無ければ空）

// 選んでいる地点の名前を保存する
static void savePlace(const String& name) {
  Preferences prefs;
  if (!prefs.begin("weather", false)) return;
  if (prefs.putString("place", name) > 0) {
    savedPlace = name;
    if (prefs.isKey("location")) prefs.remove("location");  // 以前の版が保存した番号
  }
  prefs.end();
}

// 保存してある地点を選ぶ。地点の表に無ければ初期値の横浜、それも無ければ先頭（保存した内容は変えない）
static void restorePlace() {
  int oldNumber = -1;  // 以前の版が保存した、内蔵の表の番号
  Preferences prefs;
  if (prefs.begin("weather", true)) {
    if (prefs.isKey("place")) savedPlace = prefs.getString("place");
    else if (prefs.isKey("location")) oldNumber = prefs.getInt("location", -1);
    prefs.end();
  }
  if (oldNumber >= 0 && oldNumber < LOCATION_COUNT) savePlace(LOCATIONS[oldNumber].name);
  int index = placeIndex(savedPlace);
  if (index < 0) index = placeIndex(LOCATIONS[DEFAULT_LOCATION].name);
  selectedLocation = max(index, 0);
}

// スリープの前に記録した天気を戻す。古さと日付は、表示するときに確かめる（weatherCurrent）
static void restoreWeather() {
  SavedWeather w;
  if (!loadWeather(w)) return;
  const int index = placeIndex(w.name);
  if (index < 0 || !savedWeatherIsFor(w, places[index].name, places[index].latitude, places[index].longitude)) return;
  weatherData.location = index;
  weatherData.date = w.date;
  for (int i = 0; i < WEATHER_DAYS; i++) {
    weatherData.days[i].code = w.code[i];
    weatherData.days[i].pop = w.pop[i];
  }
  weatherData.savedTime = w.time;
  Serial.printf("Weather: restored %s\n", places[index].name);
}

// 地点の表を用意した後に呼ぶ
static void weatherBegin() {
  restorePlace();
  restoreWeather();
  weatherMutex = xSemaphoreCreateMutex();
}

// 選んでいる地点の番号（書き換えるのは loop() 側だけなので、ロックせずに読む）
static int weatherLocation() { return selectedLocation; }

// 地点を選ぶ。保存してある地点と違うときだけ保存する
static void weatherSelect(int location) {
  if (location != selectedLocation) {
    if (weatherMutex) xSemaphoreTake(weatherMutex, portMAX_DELAY);
    selectedLocation = location;
    if (weatherMutex) xSemaphoreGive(weatherMutex);
  }
  if (savedPlace != places[location].name) savePlace(places[location].name);
}

// 取得が必要なら、取得中にして true を返す（呼び出し側が、取得タスクに頼む）。
// spare が false なら、起動後の最初と、地点を変えた直後だけにする
static bool weatherRequest(bool spare) {
  const int today = todayNumber();
  bool start = false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  if (!fetchBusy) {
    if (requestedLocation != selectedLocation) {
      start = true;  // 起動後の最初と、地点を変えた直後
    } else if (!spare) {
      start = false;
    } else if (fetchFailed) {
      start = millis() - fetchEndMs >= WEATHER_RETRY_MS;
    } else {
      start = weatherData.location != selectedLocation || weatherData.date != today || weatherData.savedTime != 0 ||
              millis() - weatherData.ms >= WEATHER_INTERVAL_MS;
    }
    if (start) {
      requestedLocation = selectedLocation;
      fetchBusy = true;
    }
  }
  xSemaphoreGive(weatherMutex);
  return start;
}

// 今表示してよい天気を返す（day は 0: 今日、1: 明日）。地点や日付が違うもの、古いものは false
static bool weatherCurrent(int day, int& code, int& pop) {
  if (weatherMutex == nullptr || !clockUsable()) return false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const WeatherData d = weatherData;
  xSemaphoreGive(weatherMutex);
  if (d.location != selectedLocation || d.date != todayNumber()) return false;
  // スリープの前に取得したものは、millis() では経過が分からないので、時計で計る
  const bool expired = d.savedTime != 0 ? savedAge(time(nullptr), d.savedTime, WEATHER_EXPIRE_MS / 1000) < 0
                                        : millis() - d.ms >= WEATHER_EXPIRE_MS;
  if (expired) return false;
  code = d.days[day].code;
  pop = d.days[day].pop;
  return true;
}

#endif  // WEATHER_H
