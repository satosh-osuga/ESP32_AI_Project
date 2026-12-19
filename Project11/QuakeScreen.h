// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef QUAKE_SCREEN_H
#define QUAKE_SCREEN_H

// 地震情報の画面。左に最大震度、右に震源地・マグニチュード・深さ・発生時刻、下に津波の有無を出す。
// 震源地の文字は、表示するときに、FATFS の日本語フォント（FileFont.h）からその名前の文字だけを読み込む。

#include <new>
#include "Display.h"
#include "FileFont.h"
#include "Quake.h"
#include "Settings.h"
#include "UiFonts.h"
#include "VlwFont.h"

// 配置（ずらす前の座標。ずらし分 6 ドットを右と下に残し、530x234 に収める）
static const int SCALE_W = 184;           // 左の、最大震度の枠の大きさ
static const int SCALE_H = 176;
static const int SCALE_HEADING_Y = 42;    // 「最大震度」の下端
static const int SCALE_BOTTOM_Y = 160;    // 震度の数字と弱・強の下端
static const int SCALE_GAP = 4;           // 数字と弱・強の間
static const int INFO_X = 196;            // 右側の左端
static const int INFO_RIGHT = 529;        // 右側の右端
static const int INFO_HEADING_Y = 31;     // 「地震情報」「気象庁発表」の下端
static const int NAME_CENTER_Y = 62;      // 震源地の文字の中央
static const int MAGNITUDE_Y = 132;       // マグニチュードと深さの下端
static const int DEPTH_GAP = 14;          // マグニチュードと深さの間
static const int QUAKE_TIME_Y = 173;      // 発生時刻の下端
static const int TSUNAMI_Y = 184;         // 津波の帯の上端
static const int TSUNAMI_W = 530;
static const int TSUNAMI_H = 50;

static const int NAME_WIDTH_MAX = INFO_RIGHT - INFO_X + 1;
static const int NAME_EM = 42;            // 震源地の文字の大きさ。収まらなければ、小さくする

// ---------- 震源地のフォント ----------
static String quakeName;                        // 読み込んだ（読み込もうとした）震源地
static uint8_t* quakeNameData = nullptr;
static const VlwFont* quakeNameFont = nullptr;  // 読み込めていなければ nullptr
static int quakeNameEm = 0;
static unsigned long quakeNameMs = 0;           // 最後に読み込もうとした時刻

static void freeQuakeName() {
  delete quakeNameFont;
  heap_caps_free(quakeNameData);
  quakeNameFont = nullptr;
  quakeNameData = nullptr;
}

// data のフォントを使う。メモリが足りなければ、data を解放して false
static bool setQuakeNameFont(uint8_t* data, int em) {
  freeQuakeName();
  if (data) quakeNameFont = new (std::nothrow) VlwFont(data, em * 2 / 7);
  if (!quakeNameFont) {
    heap_caps_free(data);
    Serial.println("Quake: not enough memory for the font");
    return false;
  }
  quakeNameData = data;
  quakeNameEm = em;
  return true;
}

// 震源地の文字を読み込み、1行に収まる大きさにする。失敗したら false（震源地は「---」と表示する）
static bool loadQuakeName(const char* name) {
  static const int CODES_MAX = 40;
  static uint32_t codes[CODES_MAX];
  static FileGlyph glyphs[CODES_MAX];
  freeQuakeName();
  quakeName = name;
  quakeNameMs = millis();
  if (quakeName.length() == 0 || !FFat.exists(FONT_FILE)) return false;

  int count = 0, em = 0;
  const char* error = nullptr;
  uint8_t* data = loadFileGlyphs(FONT_FILE, codes, addCodes(quakeName, codes, 0, CODES_MAX), glyphs, count, em, error);
  if (!data) {
    Serial.printf("Font %s: %s\n", FONT_FILE, error);
    return false;
  }
  const VlwFont full(data, em * 2 / 7);
  if (!full.covers(quakeName)) {
    Serial.println("Quake: characters not in the font");
    heap_caps_free(data);
    return false;
  }

  // 伸縮した文字の幅は四捨五入されるので、収まるまで1つずつ小さくする
  const int width = full.width(quakeName);
  for (int newEm = min(NAME_EM, em * NAME_WIDTH_MAX / width + 1); newEm > 0; newEm--) {
    if (!setQuakeNameFont(newScaledVlw(data, glyphs, count, em, newEm), newEm)) break;
    if (quakeNameFont->width(quakeName) <= NAME_WIDTH_MAX) break;
    freeQuakeName();
  }
  heap_caps_free(data);
  return quakeNameFont != nullptr;
}

// 震源地が変わったときと、読み込めないまま時間がたったとき（SFTP で置いている途中だった場合など）に読み込む。
// 描き直しが必要なら true
static bool updateQuakeName(const char* name) {
  if (quakeName != name) {
    loadQuakeName(name);
    return true;
  }
  if (quakeNameFont || name[0] == '\0' || millis() - quakeNameMs < QUAKE_FONT_RETRY_MS) return false;
  return loadQuakeName(name);
}

// ---------- 描画 ----------
// 震度の枠の色と、文字の色
static void scaleColors(int scale, uint16_t& background, uint16_t& text) {
  text = scale >= 40 && scale < 55 ? RGB565_BLACK : RGB565_WHITE;
  if (scale < 10) background = COLOR_SCALE_UNKNOWN;
  else if (scale < 40) background = COLOR_SCALE_LOW;
  else if (scale < 45) background = COLOR_SCALE_4;
  else if (scale < 55) background = COLOR_SCALE_5;
  else if (scale < 70) background = COLOR_SCALE_6;
  else background = COLOR_SCALE_7;
}

// 最大震度（API の値）を、数字と弱・強に分ける
static void scaleText(int scale, String& number, String& suffix) {
  suffix = "";
  if (scale < 10) number = "--";
  else if (scale < 45) number = String(scale / 10);
  else if (scale < 55) number = "5";
  else if (scale < 70) number = "6";
  else number = "7";
  if (scale >= 45 && scale < 70) suffix = scale % 10 >= 5 ? "弱" : "強";
}

static const char* tsunamiText(Tsunami tsunami) {
  switch (tsunami) {
    case TSUNAMI_CHECKING: return "津波 調査中";
    case TSUNAMI_NONE: return "津波の心配なし";
    case TSUNAMI_NON_EFFECTIVE: return "若干の海面変動（被害の心配なし）";
    case TSUNAMI_WATCH: return "津波注意報";
    case TSUNAMI_WARNING: return "津波予報（種類不明）";
    default: return "津波 不明";
  }
}

// 左端の x と、描く画素の下端の行 bottomY を指定して1行を描く。reference は、下端を合わせる文字
static void drawQuakeText(const VlwFont& font, const String& text, int x, int bottomY, uint16_t color, uint16_t background,
                          const char* reference) {
  font.drawOn(canvas, text, x + shiftX, topForBottom(font, reference, bottomY) + shiftY, color, background);
}

// 左の、最大震度の枠
static void drawScalePanel(int scale) {
  uint16_t background, color;
  String number, suffix;
  scaleColors(scale, background, color);
  scaleText(scale, number, suffix);
  canvas->fillRoundRect(shiftX, shiftY, SCALE_W, SCALE_H, 10, background);
  drawQuakeText(quakeTextFont, "最大震度", (SCALE_W - quakeTextFont.width("最大震度")) / 2, SCALE_HEADING_Y, color, background,
                "最大震度");
  const int numberW = scaleFont.width(number);
  const int suffixW = suffix.length() ? SCALE_GAP + scaleSuffixFont.width(suffix) : 0;
  const int x = (SCALE_W - numberW - suffixW) / 2;
  drawQuakeText(scaleFont, number, x, SCALE_BOTTOM_Y, color, background, "4");
  if (suffixW) drawQuakeText(scaleSuffixFont, suffix, x + numberW + SCALE_GAP, SCALE_BOTTOM_Y, color, background, "強");
}

// フォントが使えないときの画面。標準の文字で、英数字だけを出す
static void drawPlainQuakeScreen(const Quake& q) {
  char text[48];
  uint16_t background, color;
  String number, suffix;
  scaleColors(q.scale, background, color);
  scaleText(q.scale, number, suffix);
  if (suffix.length()) number += q.scale % 10 >= 5 ? "-" : "+";
  canvas->fillRoundRect(shiftX, shiftY, SCALE_W, SCALE_H, 10, background);
  drawPlainText("MAX SCALE", (SCALE_W - 9 * 18) / 2, 20, 3, color);
  drawPlainText(number.c_str(), (SCALE_W - (int)number.length() * 60) / 2, 70, 10, color);

  drawPlainText("EARTHQUAKE", INFO_X, 8, 3, COLOR_QUAKE_HEADING);
  if (q.magnitude >= 0) snprintf(text, sizeof(text), "M%.1f", q.magnitude);
  else strlcpy(text, "M--", sizeof(text));
  drawPlainText(text, INFO_X, 44, 6, COLOR_QUAKE_MAGNITUDE);
  if (q.depth >= 0) {
    snprintf(text, sizeof(text), "Depth %dkm", q.depth);
    drawPlainText(text, INFO_X, 104, 3, COLOR_QUAKE_TEXT);
  }
  const struct tm t = quakeLocalTime(q);
  snprintf(text, sizeof(text), "%d/%d %02d:%02d", t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
  drawPlainText(text, INFO_X, 136, 3, COLOR_QUAKE_TEXT);
  snprintf(text, sizeof(text), "Tsunami: %s", TSUNAMI_NAMES[q.tsunami]);
  if (tsunamiAlert(q)) canvas->fillRect(INFO_X - 4 + shiftX, 164 + shiftY, 530 - INFO_X + 4, 28, COLOR_TSUNAMI_ALERT_BG);
  drawPlainText(text, INFO_X, 170, 2, COLOR_QUAKE_TEXT);
  drawFontMessage(INFO_X - 20, 198);
  canvas->flush();
}

static void drawQuakeScreen(const Quake& q) {
  char text[48];
  canvas->fillScreen(RGB565_BLACK);
  if (!fontReady()) {
    drawPlainQuakeScreen(q);
    return;
  }
  drawScalePanel(q.scale);

  // 見出しと発表元
  drawQuakeText(quakeTextFont, "地震情報", INFO_X, INFO_HEADING_Y, COLOR_QUAKE_HEADING, RGB565_BLACK, "地震情報");
  drawQuakeText(textFont, "気象庁発表", INFO_RIGHT + 1 - textFont.width("気象庁発表"), INFO_HEADING_Y, COLOR_QUAKE_SOURCE,
                RGB565_BLACK, "気象庁発表");

  // 震源地。文字の大きさによらず、漢字の中央（ベースラインから、大きさの 0.38 倍だけ上）を揃える
  if (quakeNameFont && quakeName == q.name) {
    const int baseline = NAME_CENTER_Y + quakeNameEm * 38 / 100;
    quakeNameFont->draw(canvas, quakeName, INFO_X + shiftX, baseline - quakeNameFont->baseline() + shiftY, COLOR_QUAKE_TEXT);
  } else {
    drawQuakeText(quakeTextFont, "震源地 ---", INFO_X, NAME_CENTER_Y + 14, COLOR_QUAKE_TEXT, RGB565_BLACK, "震源地");
  }

  // マグニチュードと深さ
  if (q.magnitude >= 0) snprintf(text, sizeof(text), "M%.1f", q.magnitude);
  else strlcpy(text, "M--", sizeof(text));
  drawQuakeText(magnitudeFont, text, INFO_X, MAGNITUDE_Y, COLOR_QUAKE_MAGNITUDE, RGB565_BLACK, "M");
  if (q.depth >= 0) {
    const int x = INFO_X + magnitudeFont.width(text) + DEPTH_GAP;
    if (q.depth == 0) strlcpy(text, "ごく浅い", sizeof(text));
    else snprintf(text, sizeof(text), "深さ %dkm", q.depth);
    drawQuakeText(quakeTextFont, text, x, MAGNITUDE_Y, COLOR_QUAKE_TEXT, RGB565_BLACK, "0");
  }

  // 発生時刻
  const struct tm t = quakeLocalTime(q);
  snprintf(text, sizeof(text), "%d月%d日 %02d:%02d", t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
  drawQuakeText(quakeTextFont, text, INFO_X, QUAKE_TIME_Y, COLOR_QUAKE_TEXT, RGB565_BLACK, "0");

  // 津波。注意報と予報（種類不明）は、赤い帯に白い字で出す
  const bool alert = tsunamiAlert(q);
  const uint16_t background = alert ? COLOR_TSUNAMI_ALERT_BG : RGB565_BLACK;
  const char* tsunami = tsunamiText(q.tsunami);
  if (alert) canvas->fillRoundRect(shiftX, TSUNAMI_Y + shiftY, TSUNAMI_W, TSUNAMI_H, 8, background);
  drawQuakeText(quakeTextFont, tsunami, (TSUNAMI_W - quakeTextFont.width(tsunami)) / 2, TSUNAMI_Y + TSUNAMI_H / 2 + 14,
                COLOR_QUAKE_TEXT, background, "津波");
  canvas->flush();
}

#endif  // QUAKE_SCREEN_H
