// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_SCREEN_H
#define WEATHER_SCREEN_H

// 時計・天気の画面と、地点リストの表示

#include "Display.h"
#include "Net.h"
#include "Settings.h"
#include "VlwFont.h"
#include "Weather.h"
#include "WeatherIcons.h"
#include "FontDate32.h"
#include "FontList30.h"
#include "FontPercent52.h"
#include "FontPlace44.h"
#include "FontText26.h"
#include "FontTime104.h"

// 画面に出す内容。変わったときだけ描き直す
struct WeatherView {
  int location = -1;
  int minutes = -1;   // 0時からの分。-1 なら同期前
  int month = 0, day = 0, weekday = 0;
  int code = -1;      // 天気コード。-1 ならアイコン無し
  int pop = -1;       // 降水確率。-1 なら "--%"
  bool connected = false;
};

static bool sameView(const WeatherView& a, const WeatherView& b) {
  return a.location == b.location && a.minutes == b.minutes && a.month == b.month && a.day == b.day &&
         a.weekday == b.weekday && a.code == b.code && a.pop == b.pop && a.connected == b.connected;
}

static WeatherView currentWeatherView() {
  WeatherView v;
  v.location = weatherLocation();
  v.connected = netConnected();
  if (timeSynced()) {
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    v.minutes = t.tm_hour * 60 + t.tm_min;
    v.month = t.tm_mon + 1;
    v.day = t.tm_mday;
    v.weekday = t.tm_wday;
  }
  weatherCurrent(v.code, v.pop);
  return v;
}

static String timeText(const WeatherView& v) {
  if (v.minutes < 0) return "--:--";
  char text[16];
  snprintf(text, sizeof(text), "%02d:%02d", v.minutes / 60, v.minutes % 60);
  return text;
}

static String dateText(const WeatherView& v) {
  if (v.minutes < 0) return "";
  static const char* const WEEKDAYS[] = { "日", "月", "火", "水", "木", "金", "土" };
  char text[40];
  snprintf(text, sizeof(text), "%d月%d日(%s)", v.month, v.day, WEEKDAYS[v.weekday]);
  return text;
}

static String percentText(const WeatherView& v) {
  return v.pop < 0 ? String("--%") : String(v.pop) + "%";
}

// ---------- 描画 ----------
static const VlwFont placeFont(FontPlace44);
static const VlwFont listFont(FontList30);
static const VlwFont timeFont(FontTime104);
static const VlwFont dateFont(FontDate32);
static const VlwFont textFont(FontText26);
static const VlwFont percentFont(FontPercent52);

// 配置（ずらす前の座標。ずらし分 6 ドットを右と下に残し、530x234 に収める）。Y は文字の上端
static const int LEFT_X = 10;             // 左側の左端
static const int PLACE_Y = 6;             // 地点名
static const int TIME_Y = 66;             // 時刻
static const int DATE_Y = 160;            // 日付
static const int OFFLINE_Y = 205;         // 「WiFi未接続」
static const int RIGHT_CENTER_X = 402;    // 右側の中央
static const int TODAY_Y = 8;             // 「今日」
static const int ICON_CENTER_Y = 98;      // 天気アイコンの中央
static const int POP_CAPTION_Y = 188;     // 「降水確率」
static const int POP_NUMBER_Y = 176;      // 降水確率の数字
static const int POP_GAP = 8;             // 「降水確率」と数字の間

static void drawWeatherScreen(const WeatherView& v) {
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  // 左側：地点名、時刻、日付、接続状態
  placeFont.draw(canvas, LOCATIONS[v.location].name, LEFT_X + x, PLACE_Y + y, COLOR_PLACE);
  timeFont.draw(canvas, timeText(v), LEFT_X + x, TIME_Y + y, COLOR_TIME);
  dateFont.draw(canvas, dateText(v), LEFT_X + x, DATE_Y + y, COLOR_DATE);
  if (!v.connected) textFont.draw(canvas, "WiFi未接続", LEFT_X + x, OFFLINE_Y + y, COLOR_OFFLINE);

  // 右側：今日の天気アイコンと降水確率
  textFont.draw(canvas, "今日", RIGHT_CENTER_X - textFont.width("今日") / 2 + x, TODAY_Y + y, COLOR_CAPTION);
  drawWeatherIcon(v.code, RIGHT_CENTER_X + x, ICON_CENTER_Y + y);
  const String percent = percentText(v);
  const int captionWidth = textFont.width("降水確率");
  const int popX = RIGHT_CENTER_X - (captionWidth + POP_GAP + percentFont.width(percent)) / 2;
  textFont.draw(canvas, "降水確率", popX + x, POP_CAPTION_Y + y, COLOR_CAPTION);
  percentFont.draw(canvas, percent, popX + captionWidth + POP_GAP + x, POP_NUMBER_Y + y, COLOR_PERCENT);

  canvas->flush();
}

// 地点リスト（2列。左の列を上から下、続けて右の列）
static const int LIST_ROWS = (LOCATION_COUNT + 1) / 2;
static const int LIST_LEFT = 2;           // 左の列の左端
static const int LIST_TOP = 2;            // 1行目の上端
static const int LIST_CELL_W = 260;       // 選択枠の大きさ
static const int LIST_CELL_H = 42;
static const int LIST_PITCH_X = 266;      // 列の間隔
static const int LIST_PITCH_Y = 47;       // 行の間隔

static void drawLocationList(int cursor) {
  canvas->fillScreen(RGB565_BLACK);
  for (int i = 0; i < LOCATION_COUNT; i++) {
    const int left = LIST_LEFT + i / LIST_ROWS * LIST_PITCH_X + shiftX;
    const int top = LIST_TOP + i % LIST_ROWS * LIST_PITCH_Y + shiftY;
    const bool selected = i == cursor;
    if (selected) canvas->fillRoundRect(left, top, LIST_CELL_W, LIST_CELL_H, 8, COLOR_LIST_SELECTED_BG);
    listFont.drawOn(canvas, LOCATIONS[i].name, left + (LIST_CELL_W - listFont.width(LOCATIONS[i].name)) / 2,
                    top + (LIST_CELL_H - listFont.height()) / 2, selected ? COLOR_LIST_SELECTED_TEXT : COLOR_LIST_TEXT,
                    selected ? COLOR_LIST_SELECTED_BG : RGB565_BLACK);
  }
  canvas->flush();
}

#endif  // WEATHER_SCREEN_H
