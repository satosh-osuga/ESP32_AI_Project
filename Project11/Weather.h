// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_H
#define WEATHER_H

// 今日の天気を Open-Meteo（https://open-meteo.com/ 、APIキー不要）から取得する。
// 取得は別タスクで行い、loop() とは weatherMutex で守った変数で受け渡す。
// 送るのは地点の緯度・経度だけ（User-Agent はライブラリの既定値のまま）。シリアルには成否・地点番号・コード・確率だけを出す。

#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <time.h>
#include "Net.h"
#include "Settings.h"

struct WeatherData {
  int location;      // 地点の番号（-1 ならデータ無し）
  int date;          // 何日の天気か（yyyymmdd）
  int code;          // WMO の天気コード（-1 なら値無し）
  int pop;           // 降水確率 %（-1 なら値無し）
  unsigned long ms;  // 取得した時刻（millis）
};

// ---------- タスク間で共有する変数（weatherMutex で守る） ----------
static SemaphoreHandle_t weatherMutex = nullptr;
static WeatherData weatherData = { -1, 0, -1, -1, 0 };  // 最後に取得できた天気
static int selectedLocation = DEFAULT_LOCATION;         // 選んでいる地点
static int requestedLocation = -1;                      // 最後に取得を頼んだ地点
static bool fetchBusy = false;                          // 取得中
static bool fetchFailed = false;                        // 最後の取得が失敗した
static unsigned long fetchEndMs = 0;                    // 最後の取得が終わった時刻

static TaskHandle_t weatherTaskHandle = nullptr;

// 今日の日付（yyyymmdd）
static int todayNumber() {
  const time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

// ---------- 応答の解析 ----------
// "daily" の中の、キー名 key の配列の先頭の値を探す。無ければ nullptr
static const char* firstValue(const char* daily, const char* key) {
  char pattern[48];
  snprintf(pattern, sizeof(pattern), "\"%s\"", key);
  const char* p = strstr(daily, pattern);
  if (p == nullptr) return nullptr;
  p += strlen(pattern);
  while (*p == ' ') p++;
  if (*p++ != ':') return nullptr;
  while (*p == ' ') p++;
  if (*p++ != '[') return nullptr;
  while (*p == ' ') p++;
  return p;
}

// 配列の先頭の数値を 0〜maxValue の整数で読む。null なら -1 にする。それ以外のおかしな値なら false
static bool readNumber(const char* daily, const char* key, int maxValue, int& out) {
  const char* p = firstValue(daily, key);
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

// 応答（書き換える）から日付・天気コード・降水確率を取り出す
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

  const char* date = firstValue(daily, "time");
  int y, m, d;
  if (date == nullptr || sscanf(date, "\"%4d-%2d-%2d\"", &y, &m, &d) != 3) return false;
  out.date = y * 10000 + m * 100 + d;
  if (!readNumber(daily, "weather_code", 99, out.code)) return false;
  if (!readNumber(daily, "precipitation_probability_max", 100, out.pop)) return false;
  return out.code >= 0 || out.pop >= 0;  // 両方とも null なら失敗とする
}

// ---------- 取得（別タスク） ----------
static bool fetchWeather(int location, WeatherData& out) {
  static char body[2048];  // 応答は 600 バイトほど
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&daily=weather_code,precipitation_probability_max&timezone=Asia%%2FTokyo&forecast_days=1",
           LOCATIONS[location].latitude, LOCATIONS[location].longitude);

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

static void weatherTask(void*) {
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    xSemaphoreTake(weatherMutex, portMAX_DELAY);
    const int location = requestedLocation;
    xSemaphoreGive(weatherMutex);

    WeatherData data = { -1, 0, -1, -1, 0 };
    const bool ok = fetchWeather(location, data);

    xSemaphoreTake(weatherMutex, portMAX_DELAY);
    const bool stale = location != selectedLocation;  // 取得中に地点が変わったら、結果を捨てる
    data.ms = fetchEndMs = millis();
    if (ok && !stale) weatherData = data;
    fetchFailed = !ok;
    fetchBusy = false;
    xSemaphoreGive(weatherMutex);

    if (ok) {
      Serial.printf("Weather: OK location=%d code=%d pop=%d%s\n", location, data.code, data.pop,
                    stale ? " (discarded)" : "");
    } else {
      Serial.printf("Weather: failed location=%d\n", location);
    }
  }
}

// ---------- loop() から使う関数 ----------
static void weatherBegin() {
  Preferences prefs;
  if (prefs.begin("weather", true)) {
    const int saved = prefs.getInt("location", DEFAULT_LOCATION);
    if (saved >= 0 && saved < LOCATION_COUNT) selectedLocation = saved;
    prefs.end();
  }
  weatherMutex = xSemaphoreCreateMutex();
  if (weatherMutex == nullptr ||
      xTaskCreatePinnedToCore(weatherTask, "weather", WEATHER_TASK_STACK, nullptr, 1, &weatherTaskHandle, 0) != pdPASS) {
    weatherTaskHandle = nullptr;
    Serial.println("Weather task failed");
  }
}

// 選んでいる地点の番号（書き換えるのは loop() 側だけなので、ロックせずに読む）
static int weatherLocation() { return selectedLocation; }

// 地点を選ぶ。変わったときだけ保存する
static void weatherSelect(int location) {
  if (location == selectedLocation) return;
  if (weatherMutex) xSemaphoreTake(weatherMutex, portMAX_DELAY);
  selectedLocation = location;
  if (weatherMutex) xSemaphoreGive(weatherMutex);
  Preferences prefs;
  if (prefs.begin("weather", false)) {
    prefs.putInt("location", location);
    prefs.end();
  }
}

// 必要なときに取得を始める。ready は、WiFi につながっていて時刻も合っていること（TLS の検証と、日付の確認に時刻を使う）
static void weatherUpdate(bool ready) {
  if (!ready || weatherTaskHandle == nullptr) return;
  const int today = todayNumber();
  bool start = false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  if (!fetchBusy) {
    if (requestedLocation != selectedLocation) {
      start = true;  // 起動後の最初と、地点を変えた直後
    } else if (fetchFailed) {
      start = millis() - fetchEndMs >= WEATHER_RETRY_MS;
    } else {
      start = weatherData.location != selectedLocation || weatherData.date != today ||
              millis() - weatherData.ms >= WEATHER_INTERVAL_MS;
    }
    if (start) {
      requestedLocation = selectedLocation;
      fetchBusy = true;
    }
  }
  xSemaphoreGive(weatherMutex);
  if (start) xTaskNotifyGive(weatherTaskHandle);
}

// 今表示してよい天気を返す。地点や日付が違うもの、古いものは false
static bool weatherCurrent(int& code, int& pop) {
  if (weatherMutex == nullptr || !timeSynced()) return false;
  xSemaphoreTake(weatherMutex, portMAX_DELAY);
  const WeatherData d = weatherData;
  xSemaphoreGive(weatherMutex);
  if (d.location != selectedLocation || d.date != todayNumber() || millis() - d.ms >= WEATHER_EXPIRE_MS) return false;
  code = d.code;
  pop = d.pop;
  return true;
}

#endif  // WEATHER_H
