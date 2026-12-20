// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_SCREEN_H
#define WEATHER_SCREEN_H

// 時計・天気の画面と、地点リストの表示

#include "Display.h"
#include "Net.h"
#include "Settings.h"
#include "TransferBar.h"
#include "UiFonts.h"
#include "VlwFont.h"
#include "Weather.h"
#include "WeatherIcons.h"
#include "WeatherTest.h"

// 画面に出す内容。変わったときだけ描き直す
struct WeatherView {
  int location = -1;
  int minutes = -1;   // 0時からの分。-1 なら、まだ時刻が分からない
  int month = 0, date = 0, weekday = 0;
  int day = 0;        // 右側に出す天気（0: 今日、1: 明日）
  int code = -1;      // 天気コード。-1 ならアイコン無し
  int pop = -1;       // 降水確率。-1 なら "--%"
  int high = TEMPERATURE_NONE, low = TEMPERATURE_NONE;  // 最高気温と最低気温。TEMPERATURE_NONE なら "--°"
  bool connected = false;
  bool testing = false;  // weather test の間（「TEST」を出す）
};

static bool sameView(const WeatherView& a, const WeatherView& b) {
  return a.location == b.location && a.minutes == b.minutes && a.month == b.month && a.date == b.date &&
         a.weekday == b.weekday && a.day == b.day && a.code == b.code && a.pop == b.pop && a.connected == b.connected &&
         a.high == b.high && a.low == b.low && a.testing == b.testing;
}

// ---------- 「今日」と「明日」の切り替え ----------
static int shownDay = 0;               // 表示している天気（0: 今日、1: 明日）
static unsigned long shownDayMs = 0;   // 表示し始めた時刻

// 「今日」から始める（天気画面に入ったとき、地点リストを閉じたとき）
static void weatherDayReset() {
  shownDay = 0;
  shownDayMs = millis();
}

// 一定時間ごとに切り替える（天気画面を表示している間だけ呼ぶ）
static void weatherDayUpdate() {
  if (millis() - shownDayMs < WEATHER_DAY_SWITCH_MS) return;
  shownDayMs = millis();
  shownDay = (shownDay + 1) % WEATHER_DAYS;
}

static WeatherView currentWeatherView() {
  WeatherView v;
  v.location = weatherLocation();
  v.connected = netConnected();
  if (clockUsable()) {
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    v.minutes = t.tm_hour * 60 + t.tm_min;
    v.month = t.tm_mon + 1;
    v.date = t.tm_mday;
    v.weekday = t.tm_wday;
  }
  v.day = shownDay;
  v.testing = weatherTesting();
  if (v.testing) {
    v.day = 0;
    const WeatherSample& s = WEATHER_SAMPLES[weatherTestIndex];
    v.code = s.code;
    v.pop = s.pop;
    v.high = s.high;
    v.low = s.low;
  } else {
    DayWeather d;
    weatherCurrent(v.day, d);  // 表示してよい天気が無ければ、値無しのまま
    v.code = d.code;
    v.pop = d.pop;
    v.high = d.high;
    v.low = d.low;
  }
  return v;
}

static String dateText(const WeatherView& v) {
  if (v.minutes < 0) return "";
  static const char* const WEEKDAYS[] = { "日", "月", "火", "水", "木", "金", "土" };
  char text[40];
  snprintf(text, sizeof(text), "%d月%d日(%s)", v.month, v.date, WEEKDAYS[v.weekday]);
  return text;
}

static String percentText(const WeatherView& v) {
  return v.pop < 0 ? String("--%") : String(v.pop) + "%";
}

// ---------- 描画 ----------
// 配置（ずらす前の座標。ずらし分 6 ドットを右と下に残し、530x234 に収める）
static const int LEFT_X = 10;             // 地点名と日付の左端
static const int PLACE_BASELINE = 44;     // 地点名のベースライン
static const int OFFLINE_X = 150;         // 「WiFi未接続」の左端（3文字の地点名の右）
static const int OFFLINE_BOTTOM_Y = 47;   // 同じく下端。地点名の漢字の下端に揃える
static const int OFFLINE_PLACE_W = 134;   // 地点名の幅がこれを超えるときは、「WiFi未接続」を日付の位置に、日付の代わりに出す
static const int BOTTOM_Y = 225;          // 日付、「降水確率」、降水確率の数字の下端（この行まで描く）
static const int RIGHT_CENTER_X = 402;    // 見出しとアイコンの中央
static const int HEADING_Y = 8;           // 見出し（「今日」「明日」）の上端
static const int ICON_CENTER_Y = 98;      // 天気アイコンの中央
static const int TEST_X = 464;            // 「TEST」の左端（アイコンの右上。どのアイコンにも重ならない）
static const int TEST_BOTTOM_Y = 62;      // 同じく下端
static const int TEMPERATURE_RIGHT = 529;  // 最高・最低気温の右端（アイコンの右）
static const int HIGH_BOTTOM_Y = 104;     // 最高気温の下端
static const int LOW_BOTTOM_Y = 148;      // 最低気温の下端
static const int POP_LEFT = 293;          // 「降水確率」の左端
static const int POP_RIGHT_MAX = 529;     // 降水確率の数字の右端の限度。超える分だけ、全体を左へずらす
static const int POP_GAP = 8;             // 「降水確率」と数字の間

// 時刻の7セグメント（x 8〜320、y 62〜158）
static const int DIGIT_X[] = { 8, 84, 183, 259 };  // 各桁の左端
static const int DIGIT_Y = 62;            // 上端
static const int DIGIT_W = 62;            // 1桁の幅
static const int DIGIT_H = 97;            // 高さ（上下の半分を同じ長さにするため奇数）
static const int SEGMENT_HALF = 6;        // セグメントの太さの半分（太さは 2 倍 + 1）
static const int SEGMENT_GAP = 1;         // セグメントの端を、角の中心から離す量
static const int COLON_X = 158;           // コロンの点の左端
static const int COLON_SIZE = 13;         // コロンの点の大きさ
static const int COLON_OFFSET = 21;       // コロンの点の中心の、時刻の中央からの距離

// 横のセグメント。(x0, y) から (x1, y) まで、両端を斜めに切った六角形
static void segmentH(int x0, int x1, int y, uint16_t color) {
  for (int i = -SEGMENT_HALF; i <= SEGMENT_HALF; i++) {
    const int left = x0 + SEGMENT_GAP + abs(i), right = x1 - SEGMENT_GAP - abs(i);
    canvas->fillRect(left, y + i, right - left + 1, 1, color);
  }
}

// 縦のセグメント。(x, y0) から (x, y1) まで
static void segmentV(int x, int y0, int y1, uint16_t color) {
  for (int i = -SEGMENT_HALF; i <= SEGMENT_HALF; i++) {
    const int top = y0 + SEGMENT_GAP + abs(i), bottom = y1 - SEGMENT_GAP - abs(i);
    canvas->fillRect(x + i, top, 1, bottom - top + 1, color);
  }
}

// 左上が (x, y) の1桁を描く。digit が 0〜9 以外なら横棒。
// 消灯のセグメントも、暗い色で描く。セグメントどうしは重ならないので、描く順番は問わない
static void drawDigit(int digit, int x, int y) {
  // 下位から順に、上、右上、右下、下、左下、左上、中央
  static const uint8_t SEGMENTS[] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
  const int bits = digit >= 0 && digit <= 9 ? SEGMENTS[digit] : 0x40;
  const int left = x + SEGMENT_HALF, right = x + DIGIT_W - 1 - SEGMENT_HALF;
  const int top = y + SEGMENT_HALF, middle = y + DIGIT_H / 2, bottom = y + DIGIT_H - 1 - SEGMENT_HALF;
  const auto color = [bits](int segment) { return (bits >> segment & 1) != 0 ? COLOR_TIME : COLOR_TIME_OFF; };
  segmentH(left, right, top, color(0));
  segmentV(right, top, middle, color(1));
  segmentV(right, middle, bottom, color(2));
  segmentH(left, right, bottom, color(3));
  segmentV(left, middle, bottom, color(4));
  segmentV(left, top, middle, color(5));
  segmentH(left, right, middle, color(6));
}

// 時刻 HH:MM を描く。minutes が負（時刻が分からない）なら --:--
static void drawTime(int minutes, int x, int y) {
  const int hour = minutes / 60, minute = minutes % 60;
  const int digits[] = { hour / 10, hour % 10, minute / 10, minute % 10 };
  for (int i = 0; i < 4; i++) drawDigit(minutes < 0 ? -1 : digits[i], DIGIT_X[i] + x, DIGIT_Y + y);
  const int colonY = DIGIT_Y + DIGIT_H / 2 - COLON_SIZE / 2 + y;
  canvas->fillRect(COLON_X + x, colonY - COLON_OFFSET, COLON_SIZE, COLON_SIZE, COLOR_TIME);
  canvas->fillRect(COLON_X + x, colonY + COLON_OFFSET, COLON_SIZE, COLON_SIZE, COLOR_TIME);
}

// 気温を1つ描く。右端と、下端の行を揃える
static void drawTemperature(int value, int bottomY, uint16_t color) {
  const String text = value == TEMPERATURE_NONE ? String("--°") : String(value) + "°";
  int left = 0, top = 0, right = 0, bottom = 0;
  temperatureFont.inkBounds(text, 0, left, top, right, bottom);
  temperatureFont.draw(canvas, text, TEMPERATURE_RIGHT + 1 - right + shiftX, topForBottom(temperatureFont, "0", bottomY) + shiftY, color);
}

// 「降水確率」と数字を描く
static void drawPop(const String& percent, int x, int y) {
  int left = 0, top = 0, right = 0, bottom = 0;
  textFont.inkBounds("降水確率", 0, left, top, right, bottom);
  int captionX = POP_LEFT - left;
  const int numberOffset = textFont.width("降水確率") + POP_GAP;
  percentFont.inkBounds(percent, 0, left, top, right, bottom);
  captionX -= max(0, captionX + numberOffset + right - 1 - POP_RIGHT_MAX);
  textFont.draw(canvas, "降水確率", captionX + x, topForBottom(textFont, "降水確率", BOTTOM_Y) + y, COLOR_CAPTION);
  percentFont.draw(canvas, percent, captionX + numberOffset + x, topForBottom(percentFont, "0%", BOTTOM_Y) + y, COLOR_PERCENT);
}

static void drawWeatherScreen(const WeatherView& v) {
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  // 左側：地点名、接続状態、時刻、日付
  const char* label = placeLabels[v.location];
  placeFont.draw(canvas, label, LEFT_X + x, PLACE_BASELINE - placeFont.baseline() + y, COLOR_PLACE);
  bool showDate = true;
  if (!v.connected) {
    const bool beside = placeFont.width(label) <= OFFLINE_PLACE_W;
    textFont.draw(canvas, "WiFi未接続", (beside ? OFFLINE_X : LEFT_X) + x,
                  topForBottom(textFont, "未接続", beside ? OFFLINE_BOTTOM_Y : BOTTOM_Y) + y, COLOR_OFFLINE);
    showDate = beside;
  }
  drawTime(v.minutes, x, y);
  // 日付は漢字の下端で揃える（曜日のかっこは、少し下に出る）
  if (showDate) dateFont.draw(canvas, dateText(v), LEFT_X + x, topForBottom(dateFont, "月日", BOTTOM_Y) + y, COLOR_DATE);

  // 右側：今日か明日の、見出し、天気アイコン、降水確率
  const char* heading = v.day == 0 ? "今日" : "明日";
  textFont.draw(canvas, heading, RIGHT_CENTER_X - textFont.width(heading) / 2 + x, HEADING_Y + y, COLOR_CAPTION);
  drawWeatherIcon(v.code, RIGHT_CENTER_X + x, ICON_CENTER_Y + y);
  if (v.testing && fontReady()) {
    textFont.draw(canvas, "TEST", TEST_X + x, topForBottom(textFont, "E", TEST_BOTTOM_Y) + y, COLOR_WEATHER_TEST);
  } else if (v.testing) {
    drawPlainText("TEST", TEST_X, TEST_BOTTOM_Y - 13, 2, COLOR_WEATHER_TEST);
  }
  drawTemperature(v.high, HIGH_BOTTOM_Y, COLOR_TEMP_HIGH);
  drawTemperature(v.low, LOW_BOTTOM_Y, COLOR_TEMP_LOW);
  if (transferShown.visible) drawTransferBar(TRANSFER_WEATHER);  // 一番下の欄は、日付と降水確率の代わりに出す
  else drawPop(percentText(v), x, y);
  drawFontMessage(LEFT_X, 6);

  canvas->flush();
}

// 地点リスト（5地点までは1列、それより多ければ2列。左の列を上から下、続けて右の列）
static const int LIST_COLUMN_ROWS = 5;    // 1列に入る行数
static const int LIST_AREA_W = 530;       // 表示に使う範囲（ずらし分 6 ドットを右と下に残す）。この中央に置く
static const int LIST_AREA_H = 234;
static const int LIST_CELL_W = 260;       // 選択枠の大きさ
static const int LIST_CELL_H = 42;
static const int LIST_PITCH_X = 266;      // 列の間隔
static const int LIST_PITCH_Y = 47;       // 行の間隔
static const int LIST_BASELINE = 32;      // 選択枠の上端から、文字のベースラインまで

static void drawLocationList(int cursor) {
  canvas->fillScreen(RGB565_BLACK);
  const int columns = placeCount <= LIST_COLUMN_ROWS ? 1 : 2;
  const int rows = (placeCount + columns - 1) / columns;
  const int originX = (LIST_AREA_W - (columns - 1) * LIST_PITCH_X - LIST_CELL_W) / 2;
  const int originY = (LIST_AREA_H - (rows - 1) * LIST_PITCH_Y - LIST_CELL_H) / 2;
  for (int i = 0; i < placeCount; i++) {
    const char* label = placeLabels[i];
    const int left = originX + i / rows * LIST_PITCH_X + shiftX;
    const int top = originY + i % rows * LIST_PITCH_Y + shiftY;
    const bool selected = i == cursor;
    if (selected) canvas->fillRoundRect(left, top, LIST_CELL_W, LIST_CELL_H, 8, COLOR_LIST_SELECTED_BG);
    listFont.drawOn(canvas, label, left + (LIST_CELL_W - listFont.width(label)) / 2, top + LIST_BASELINE - listFont.baseline(),
                    selected ? COLOR_LIST_SELECTED_TEXT : COLOR_LIST_TEXT, selected ? COLOR_LIST_SELECTED_BG : RGB565_BLACK);
  }
  if (!fontReady()) {  // 地点名を出せないので、案内だけにする
    canvas->fillScreen(RGB565_BLACK);
    drawFontMessage(LEFT_X, 6);
  }
  canvas->flush();
}

#endif  // WEATHER_SCREEN_H
