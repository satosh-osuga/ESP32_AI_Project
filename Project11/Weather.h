// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_H
#define WEATHER_H

// 今日と明日の天気・降水確率・最高気温・最低気温を Open-Meteo（https://open-meteo.com/ 、APIキー不要）から取得する。
// 地点の表にある全地点を、1回の問い合わせでまとめて取得する。地点を変えても、持っている値をすぐに表示できる。
// 利用の上限（無料は 1日 10,000 回）には、問い合わせ1回が地点の数だけ数えられる（10 地点なら 10 回分）。
// 取得は別タスク（FetchTask.h）で行い、loop() とは weatherMutex で守った変数で受け渡す。
// 最後に取得できた天気は RTC メモリと NVS にも記録し（SleepStore.h）、起動した直後は、取り直すまでそれを表示する。
// 送るのは地点の緯度・経度だけ（User-Agent はライブラリの既定値のまま）。シリアルには、選んでいる地点の名前・コード・確率と、取得できた地点の数だけを出す。

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <time.h>
#include "Net.h"
#include "Places.h"
#include "Settings.h"
#include "SleepStore.h"

static const int WEATHER_DAYS = 2;  // 取得する日数（0: 今日、1: 明日）
static const size_t WEATHER_BODY_MAX = 16384;  // 応答の大きさの上限（10 地点で 5KB ほど）

struct DayWeather {
  int code = -1;  // WMO の天気コード（-1 なら値無し）
  int pop = -1;   // 降水確率 %（-1 なら値無し）
  int high = TEMPERATURE_NONE;  // 最高気温 ℃（TEMPERATURE_NONE なら値無し）
  int low = TEMPERATURE_NONE;   // 最低気温 ℃
};

// 1地点分の天気
struct WeatherData {
  int date = 0;                   // 1件目（今日）の日付（yyyymmdd）。0 ならデータ無し
  DayWeather days[WEATHER_DAYS];  // 今日、明日
  unsigned long ms = 0;           // 取得した時刻（millis）
  uint32_t time = 0;              // 取得した時刻（UNIX 時間の秒）
  bool restored = false;          // 前回の記録から戻した（ms は使えない）
};

// ---------- タスク間で共有する変数（weatherMutex で守る） ----------
static SemaphoreHandle_t weatherMutex = nullptr;
static WeatherData weatherData[PLACE_MAX];              // 最後に取得できた天気（地点の表の番号の順）
static int selectedLocation = 0;                        // 選んでいる地点（地点の表の番号）
static bool weatherRequested = false;                   // 起動後に一度でも取得を頼んだ
static bool weatherFetched = false;                     // 起動後の最初の取得が終わった（成功でも失敗でも）
static bool fetchBusy = false;                          // 取得中
static bool fetchFailed = false;                        // 最後の取得が失敗した
static unsigned long fetchEndMs = 0;                    // 最後の取得が終わった時刻（成功でも失敗でも）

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

// 配列の index 番目の気温を、四捨五入した整数で読む。値が無いか、おかしければ TEMPERATURE_NONE
static int readTemperature(const char* daily, const char* key, int index) {
  const char* p = arrayValue(daily, key, index);
  if (p == nullptr || !(*p == '-' || (*p >= '0' && *p <= '9'))) return TEMPERATURE_NONE;
  char* end = nullptr;
  const double value = strtod(p, &end);
  while (*end == ' ') end++;
  if (end == p || (*end != ',' && *end != ']') || !(value > -100 && value < 100)) return TEMPERATURE_NONE;
  return (int)lround(value);
}

// 配列の index 番目の日付を yyyymmdd で読む。おかしければ 0
static int readDate(const char* daily, int index) {
  const char* p = arrayValue(daily, "time", index);
  int y, m, d;
  if (p == nullptr || sscanf(p, "\"%4d-%2d-%2d\"", &y, &m, &d) != 3) return 0;
  return y * 10000 + m * 100 + d;
}

// 1地点分の応答（書き換える）から2日分の日付・天気コード・降水確率を取り出す。値が無いか、おかしければ false。
// 気温だけが無いか、おかしいときは、気温だけを値無しにする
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
    day.high = readTemperature(daily, "temperature_2m_max", i);
    day.low = readTemperature(daily, "temperature_2m_min", i);
    if (day.code >= 0 || day.pop >= 0) any = true;
  }
  return any;  // 2日分とも、すべて null なら失敗とする
}

// p の '{' に対応する '}' の位置。途中で切れていれば nullptr
static char* objectEnd(char* p) {
  int depth = 0;
  bool quoted = false;
  for (; *p != '\0'; p++) {
    if (quoted) {
      if (*p == '\\' && p[1] != '\0') p++;
      else if (*p == '"') quoted = false;
    } else if (*p == '"') {
      quoted = true;
    } else if (*p == '{') {
      depth++;
    } else if (*p == '}' && --depth == 0) {
      return p;
    }
  }
  return nullptr;
}

static char* skipSpaces(char* p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  return p;
}

// 応答（書き換える）から count 地点分を out に取り出す。応答は、頼んだ順に並んだ地点ごとの配列（1地点だけなら配列にならない）。
// 2件目からは、番号 location_id（1 から）が付くので、順番が合っていることを確かめる。
// 途中で切れている、件数や順番が合わないときは false。値の無い地点は、out の date が 0 になる
static bool parseWeatherList(char* body, int count, WeatherData* out) {
  char* p = skipSpaces(body);
  const bool list = *p == '[';
  if (list) p = skipSpaces(p + 1);
  for (int i = 0; i < count; i++) {
    out[i] = WeatherData();
    if (i > 0) {
      if (!list || *p != ',') return false;  // 件数が足りない
      p = skipSpaces(p + 1);
    }
    char* end = *p == '{' ? objectEnd(p) : nullptr;
    if (end == nullptr) return false;
    const char next = end[1];
    end[1] = '\0';  // この地点の中だけを見る
    const char* id = strstr(p, "\"location_id\":");
    if (id != nullptr && atoi(id + 14) != i) return false;
    if (!parseWeather(p, out[i])) out[i] = WeatherData();
    end[1] = next;
    p = skipSpaces(end + 1);
  }
  if (list) {
    if (*p != ']') return false;  // 件数が多い
    p = skipSpaces(p + 1);
  }
  return *p == '\0';
}

// ---------- 取得（別タスク） ----------
// 本文を body（size バイト）に読む。大きすぎるときは false（途中で切れたかどうかは、解析で分かる）
static bool readBody(HTTPClient& http, char* body, size_t size) {
  size_t length = 0;
  const int total = http.getSize();  // 分からなければ -1（切断されるまで読む）
  const unsigned long startMs = millis();
  NetworkClient* stream = http.getStreamPtr();
  while (stream != nullptr && length < size - 1 && millis() - startMs < (unsigned long)WEATHER_TIMEOUT_MS) {
    if (total >= 0 && length >= (size_t)total) break;
    if (stream->available() > 0) {
      const int n = stream->read((uint8_t*)body + length, size - 1 - length);
      if (n <= 0) break;
      length += n;
    } else if (!stream->connected()) {
      break;
    } else {
      delay(10);
    }
  }
  body[length] = '\0';
  return length < size - 1;
}

// 全地点の天気を取得する。body は応答を入れる場所（WEATHER_BODY_MAX バイト）
static bool requestWeather(char* body, WeatherData* out) {
  String latitudes, longitudes;
  for (int i = 0; i < placeCount; i++) {
    char text[16];
    snprintf(text, sizeof(text), "%s%.4f", i > 0 ? "," : "", places[i].latitude);
    latitudes += text;
    snprintf(text, sizeof(text), "%s%.4f", i > 0 ? "," : "", places[i].longitude);
    longitudes += text;
  }
  char url[640];  // 10 地点で 400 文字ほど
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
           "&daily=weather_code,precipitation_probability_max,temperature_2m_max,temperature_2m_min"
           "&timezone=Asia%%2FTokyo&forecast_days=%d",
           latitudes.c_str(), longitudes.c_str(), WEATHER_DAYS);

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
  const bool received = status == HTTP_CODE_OK && readBody(http, body, WEATHER_BODY_MAX);
  http.end();
  if (status != HTTP_CODE_OK) {
    Serial.printf("Weather: HTTP status %d\n", status);
    return false;
  }
  if (!received || !parseWeatherList(body, placeCount, out)) {
    Serial.println("Weather: unexpected response");
    return false;
  }
  return true;
}

// 全地点の天気を取得する。戻り値は、値を取得できた地点の数（失敗なら 0）
static int fetchWeather(WeatherData* out) {
  char* body = (char*)heap_caps_malloc(WEATHER_BODY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (body == nullptr) {
    Serial.println("Weather: not enough memory");
    return 0;
  }
  const bool ok = requestWeather(body, out);
  heap_caps_free(body);
  if (!ok) return 0;

  const int today = todayNumber();
  int count = 0;
  for (int i = 0; i < placeCount; i++) {
    if (out[i].date == 0) continue;
    if (out[i].date != today) {  // 日付が変わる前後など
      Serial.println("Weather: date mismatch");
      return 0;
    }
    count++;
  }
  if (count == 0) Serial.println("Weather: no values");
  return count;
}

// 持っている天気を、スリープからの復帰に備えて記録する（weatherMutex を取ってから呼ぶ）。戻り値は、記録した内容
static const SavedWeather& rememberWeather() {
  static_assert(sizeof(SavedPlace::name) >= sizeof(Place::name) && WEATHER_DAYS == 2, "SavedPlace is too small");
  static SavedWeather w;
  memset(&w, 0, sizeof(w));
  for (int i = 0; i < placeCount; i++) {
    const WeatherData& data = weatherData[i];
    if (data.date == 0) continue;
    SavedPlace& saved = w.places[i];
    strlcpy(saved.name, places[i].name, sizeof(saved.name));
    saved.latitude = places[i].latitude;
    saved.longitude = places[i].longitude;
    saved.time = data.time;
    saved.date = data.date;
    for (int k = 0; k < WEATHER_DAYS; k++) {
      saved.code[k] = data.days[k].code;
      saved.pop[k] = data.days[k].pop;
      saved.high[k] = data.days[k].high;
      saved.low[k] = data.days[k].low;
    }
  }
  saveWeather(w);
  return w;
}

// 1回分の取得。値の無かった地点は、前の値を残す（古くなれば、表示するときに期限切れになる）
static void runWeatherFetch() {
  static WeatherData data[PLACE_MAX];
  const int count = fetchWeather(data);
  const SavedWeather* saved = nullptr;

  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const int location = selectedLocation;
  fetchEndMs = millis();
  for (int i = 0; i < placeCount && count > 0; i++) {
    if (data[i].date == 0) continue;
    data[i].ms = fetchEndMs;
    data[i].time = (uint32_t)time(nullptr);
    weatherData[i] = data[i];
  }
  if (count > 0) saved = &rememberWeather();
  fetchFailed = count == 0;
  fetchBusy = false;
  weatherFetched = true;
  xSemaphoreGive(weatherMutex);
  if (saved != nullptr) storeWeather(*saved);  // 時間がかかるので、weatherMutex を返してから書く

  if (count > 0) {
    const DayWeather* days = data[location].days;
    Serial.printf("Weather: OK %s today code=%d pop=%d temp=%d/%d, tomorrow code=%d pop=%d temp=%d/%d (%d/%d places)\n",
                  places[location].name, days[0].code, days[0].pop, days[0].high, days[0].low, days[1].code, days[1].pop,
                  days[1].high, days[1].low, count, placeCount);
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

// 前回の記録の天気を、地点ごとに戻す。古さと日付は、表示するときに確かめる（weatherUsable）
static void restoreWeather() {
  static SavedWeather w;
  if (!loadWeather(w)) return;
  int count = 0;
  for (int i = 0; i < placeCount; i++) {
    const SavedPlace* saved = findSavedPlace(w, places[i].name, places[i].latitude, places[i].longitude);
    if (saved == nullptr) continue;
    WeatherData& data = weatherData[i];
    data.date = saved->date;
    data.time = saved->time;
    data.restored = true;
    for (int k = 0; k < WEATHER_DAYS; k++) {
      data.days[k].code = saved->code[k];
      data.days[k].pop = saved->pop[k];
      data.days[k].high = saved->high[k];
      data.days[k].low = saved->low[k];
    }
    count++;
  }
  Serial.printf("Weather: restored %d/%d places\n", count, placeCount);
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

// 今日の値で、期限内か
static bool weatherUsable(const WeatherData& d) {
  if (d.date == 0 || d.date != todayNumber()) return false;
  // 起動の前に取得したものは、millis() では経過が分からないので、時計で計る
  return d.restored ? savedAge(time(nullptr), d.time, WEATHER_EXPIRE_MS / 1000) >= 0 : millis() - d.ms < WEATHER_EXPIRE_MS;
}

// 起動後の最初の取得が、まだ終わっていないか
static bool weatherFirstPending() {
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const bool pending = !weatherFetched;
  xSemaphoreGive(weatherMutex);
  return pending;
}

// 取得が必要なら、取得中にして true を返す（呼び出し側が、取得タスクに頼む）。
// spare が false なら、起動後の最初だけにする。地点を変えただけでは取得しない
static bool weatherRequest(bool spare) {
  bool start = false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  if (!fetchBusy) {
    if (!weatherRequested) {
      start = true;
    } else if (spare) {
      // 失敗した後と、選んでいる地点の値が無いか古いとき（日付が変わった直後など）は、前の取得から WEATHER_RETRY_MS 後
      const bool soon = fetchFailed || !weatherUsable(weatherData[selectedLocation]);
      start = millis() - fetchEndMs >= (soon ? WEATHER_RETRY_MS : WEATHER_INTERVAL_MS);
    }
    if (start) weatherRequested = fetchBusy = true;
  }
  xSemaphoreGive(weatherMutex);
  return start;
}

// 今表示してよい天気を返す（day は 0: 今日、1: 明日）。日付が違うもの、古いものは false
static bool weatherCurrent(int day, DayWeather& out) {
  if (weatherMutex == nullptr || !clockUsable()) return false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const WeatherData d = weatherData[selectedLocation];
  xSemaphoreGive(weatherMutex);
  if (!weatherUsable(d)) return false;
  out = d.days[day];
  return true;
}

#endif  // WEATHER_H
