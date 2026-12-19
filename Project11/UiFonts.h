// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef UI_FONTS_H
#define UI_FONTS_H

// 画面の文字のフォント。すべて FATFS の日本語フォント（FONT_FILE。FileFont.h）から作る。
// 起動時に、画面で使う文字と地点名の文字だけを読み、下の表の大きさに伸縮して PSRAM に置く。描くたびにファイルは読まない。
// 震源地の文字だけは、表示するときに読む（QuakeScreen.h）。
// フォントが無い・壊れているときは、文字の代わりに案内を出す（drawFontMessage）。SFTP で置くと、再起動しなくても読み込む。

#include <new>
#include "Display.h"
#include "FileFont.h"
#include "Places.h"
#include "Settings.h"
#include "VlwFont.h"

static const uint8_t EMPTY_FONT[24] = {};       // 文字数 0 のフォント。読み込む前は、何も描かない
static VlwFont placeFont(EMPTY_FONT);           // 天気画面の地点名
static VlwFont listFont(EMPTY_FONT);            // 地点リスト
static VlwFont dateFont(EMPTY_FONT);            // 日付
static VlwFont textFont(EMPTY_FONT);            // 見出し、転送の進捗など
static VlwFont percentFont(EMPTY_FONT);         // 降水確率の数字
static VlwFont temperatureFont(EMPTY_FONT);     // 最高・最低気温
static VlwFont scaleFont(EMPTY_FONT);           // 震度の数字
static VlwFont scaleSuffixFont(EMPTY_FONT);     // 震度の弱・強
static VlwFont magnitudeFont(EMPTY_FONT);       // マグニチュード
static VlwFont quakeTextFont(EMPTY_FONT);       // 地震の画面の見出しと文
static VlwFont rssiFont(EMPTY_FONT);            // 電波強度画面の目盛りとラベル
static VlwFont channelFont(EMPTY_FONT);         // 電波強度画面のチャンネル番号と単位、転送の進捗
static VlwFont sleepFont(EMPTY_FONT);           // 「SLEEP」

struct UiFont {
  VlwFont* font;
  int em;             // 文字の大きさ（漢字の幅）。0 なら、ファイルの大きさのまま
  const char* chars;  // 使う文字（ここに無い文字は描かれない）
  bool places;        // 地点名の文字も使う
};
static const UiFont UI_FONTS[] = {
  { &placeFont, 44, "-", true },
  { &listFont, 30, "-", true },
  { &dateFont, 32, "0123456789月日(火水木金土)", false },
  { &textFont, 26, "今日明降水確率WiFi未接続気象庁発表TES受送信0123456789.%KMB", false },
  { &percentFont, 52, "0123456789%-", false },
  { &temperatureFont, 36, "0123456789-°", false },
  { &scaleFont, 128, "1234567-", false },
  { &scaleSuffixFont, 72, "弱強", false },
  { &magnitudeFont, 60, "M.0123456789-", false },
  { &quakeTextFont, 32, "0123456789:-km最大震度地情報源深さごく浅い月日津波調査中の心配なし若干海面変動（被害）注意予種類不明", false },
  { &rssiFont, 0, "0123456789RSI", false },
  { &channelFont, 20, "0123456789dBm受送信.%KM", false },  // これより大きいと、隣の番号とくっつく
  { &sleepFont, 38, "SLEP", false },
};
static const int UI_FONT_COUNT = sizeof(UI_FONTS) / sizeof(UI_FONTS[0]);
static const int UI_CODES_MAX = 320;  // 全体の文字数の上限（地点名は、最大で PLACE_MAX * PLACE_NAME_UNITS 文字）

static const char* fontError = "not found";  // 使えない理由。nullptr なら、使える

static bool fontReady() { return fontError == nullptr; }

// ファイルを読み、表のフォントをすべて作る。失敗したら理由を返す（成功なら nullptr）
static const char* buildUiFonts(uint32_t* codes, FileGlyph* glyphs, FileGlyph* chosen) {
  int codeCount = 0;
  for (const UiFont& f : UI_FONTS) codeCount = addCodes(f.chars, codes, codeCount, UI_CODES_MAX);
  for (int i = 0; i < placeCount; i++) codeCount = addCodes(places[i].name, codes, codeCount, UI_CODES_MAX);
  int count = 0, em = 0;
  const char* error = nullptr;
  uint8_t* source = loadFileGlyphs(FONT_FILE, codes, codeCount, glyphs, count, em, error);
  if (!source) return error;

  uint8_t* data[UI_FONT_COUNT] = {};
  for (int i = 0; i < UI_FONT_COUNT && !error; i++) {
    const UiFont& f = UI_FONTS[i];
    int used = addCodes(f.chars, codes, 0, UI_CODES_MAX);
    for (int k = 0; f.places && k < placeCount; k++) used = addCodes(places[k].name, codes, used, UI_CODES_MAX);
    const int chosenCount = chooseGlyphs(glyphs, count, codes, used, chosen);
    data[i] = newScaledVlw(source, chosen, chosenCount, em, f.em ? f.em : em);
    if (!data[i]) error = "not enough memory";
  }
  heap_caps_free(source);
  for (int i = 0; i < UI_FONT_COUNT; i++) {
    if (error) heap_caps_free(data[i]);
    else *UI_FONTS[i].font = VlwFont(data[i], (UI_FONTS[i].em ? UI_FONTS[i].em : em) * 2 / 7);  // 以後、解放しない
  }
  return error;
}

// ---------- 地点ごとの表示 ----------
static const int PLACE_WIDTH_MAX = 272;       // 天気画面の地点名の幅の上限（右側の表示に重ならない）
static const int PLACE_LIST_WIDTH_MAX = 248;  // 地点リストの地点名の幅の上限（選択枠に収まる）

static const char* placeLabels[PLACE_MAX];    // 表示する文字列。地点名か、フォントに文字が無ければ「---」

// 地点ごとの表示を決める。幅が収まらない地点は、removeWide なら表から外し、そうでなければ「---」と表示する
static void layoutPlaceLabels(bool removeWide) {
  int kept = 0;
  for (int i = 0; i < placeCount; i++) {
    const Place p = places[i];
    const bool covered = placeFont.covers(p.name);
    const bool wide = covered && (placeFont.width(p.name) > PLACE_WIDTH_MAX || listFont.width(p.name) > PLACE_LIST_WIDTH_MAX);
    if (fontReady() && !covered) Serial.printf("Location %s: characters not in the font\n", p.name);
    if (wide) Serial.printf("Location %s: too wide\n", p.name);
    if (wide && removeWide) continue;
    places[kept] = p;
    placeLabels[kept] = covered && !wide ? places[kept].name : "---";
    kept++;
  }
  placeCount = kept;
}

// ---------- 読み込み ----------
static size_t fontTriedSize = 0;  // 最後に読もうとしたファイルの大きさと更新日時（同じファイルを何度も読まないため）
static time_t fontTriedTime = 0;

// フォントを読み込む。使えるようになったら true。前に失敗したときと同じファイルなら、読まない
static bool loadUiFonts() {
  if (!FFat.exists(FONT_FILE)) {
    fontError = "not found";
    fontTriedSize = 0;
    return false;
  }
  File f = FFat.open(FONT_FILE, "r");
  const size_t size = f ? f.size() : 0;
  const time_t modified = f ? f.getLastWrite() : 0;
  f.close();
  if (fontTriedSize != 0 && size == fontTriedSize && modified == fontTriedTime) return false;
  fontTriedSize = size;
  fontTriedTime = modified;

  const unsigned long startMs = millis();
  uint8_t* work = (uint8_t*)heap_caps_malloc(UI_CODES_MAX * (sizeof(uint32_t) + sizeof(FileGlyph) * 2), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (work) {
    uint32_t* codes = (uint32_t*)work;
    FileGlyph* glyphs = (FileGlyph*)(codes + UI_CODES_MAX);
    fontError = buildUiFonts(codes, glyphs, glyphs + UI_CODES_MAX);
    heap_caps_free(work);
  } else {
    fontError = "not enough memory";
  }
  if (fontError) Serial.printf("Font %s: %s\n", FONT_FILE, fontError);
  else Serial.printf("Font %s loaded in %lu ms\n", FONT_FILE, millis() - startMs);
  return fontReady();
}

// 地点の表を用意した後に呼ぶ。fsOk は、FATFS をマウントできたか
static void uiFontsBegin(bool fsOk) {
  if (!fsOk || !loadUiFonts()) {
    if (fontTriedSize == 0) Serial.printf("Font %s not found\n", FONT_FILE);
    layoutPlaceLabels(false);
    return;
  }
  layoutPlaceLabels(true);
  if (placeCount == 0) {  // すべて幅が収まらなかった
    Serial.println("Using the built-in locations");
    placesUseBuiltin();
    fontTriedSize = 0;
    loadUiFonts();  // 内蔵の表の文字を読み直す（前のフォントは解放しないが、1回だけ）
    layoutPlaceLabels(false);
  }
}

// フォントが使えない間、SFTP で置かれていないかを調べて読み込む。使えるようになったら true（描き直しが必要）。
// 地点の番号は天気の取得でも使うので、幅の収まらない地点があっても、表からは外さない
static bool uiFontsUpdate(bool busy) {
  static unsigned long checkMs = 0;
  if (fontReady() || busy || millis() - checkMs < FONT_RETRY_MS) return false;
  checkMs = millis();
  if (!loadUiFonts()) return false;
  layoutPlaceLabels(false);
  return true;
}

// ---------- 描画の補助 ----------
// 基準の文字 reference の、描かれる画素の下端の行を bottomY にするための、文字の上端の Y。
// 基準を決めておき、表示する値によって上下に動かないようにする
static int topForBottom(const VlwFont& font, const char* reference, int bottomY) {
  int left = 0, top = 0, right = 0, bottom = 0;
  font.inkBounds(reference, 0, left, top, right, bottom);
  return bottomY - (bottom - 1);
}

// 画面に標準の（フォントのファイルを使わない）文字で1行を描く。フォントが使えないときだけ使う
static void drawPlainText(const char* text, int x, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(x + shiftX, y + shiftY);
  canvas->print(text);
}

// フォントが使えないときの案内を、(x, y) を左上として描く（幅 348、高さ 34）。使えるなら、何もしない
static void drawFontMessage(int x, int y) {
  if (fontReady()) return;
  drawPlainText(strcmp(fontError, "not found") == 0 ? "Font not found" : "Font error", x, y, 2, COLOR_FONT_MESSAGE);
  drawPlainText("Copy NotoSansJP24.vlw by SFTP", x, y + 20, 2, COLOR_FONT_MESSAGE);
}

#endif  // UI_FONTS_H
