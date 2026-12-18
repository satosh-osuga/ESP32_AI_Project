// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef PLACE_FONT_H
#define PLACE_FONT_H

// 地点名のフォント。内蔵フォントは、内蔵の地点の漢字だけ。FATFS に日本語フォント（FileFont.h）があれば、
// 起動時に、地点の表に出てくる文字だけを PSRAM に読み込んで使う。地点リストの文字は、同じ文字を縮小して作る。
// ファイルが無い・壊れている・文字が足りない場合は、内蔵フォントを使う。それでも足りない地点は「---」と表示する。

#include <new>
#include "FileFont.h"
#include "Places.h"
#include "Settings.h"
#include "VlwFont.h"
#include "FontList30.h"
#include "FontPlace44.h"

static const VlwFont placeFont(FontPlace44);  // 内蔵フォント（天気画面）
static const VlwFont listFont(FontList30);    // 内蔵フォント（地点リスト）

static const int PLACE_WIDTH_MAX = 272;       // 天気画面の地点名の幅の上限（右側の表示に重ならない）
static const int PLACE_LIST_WIDTH_MAX = 248;  // 地点リストの地点名の幅の上限（選択枠に収まる）
static const int LIST_EM = 30;                // 地点リストの文字の大きさ

static const int PLACE_CODES_MAX = PLACE_MAX * PLACE_NAME_UNITS;

// ファイルから地点の表の文字を読み込み、天気画面用と地点リスト用のフォントを作る。失敗したら理由を返す（成功なら nullptr）
static const char* loadPlaceFont(const VlwFont*& placeOut, const VlwFont*& listOut) {
  static uint32_t codes[PLACE_CODES_MAX];
  static FileGlyph glyphs[PLACE_CODES_MAX];
  int codeCount = 0;
  for (int i = 0; i < placeCount; i++) codeCount = addCodes(places[i].name, codes, codeCount, PLACE_CODES_MAX);
  int count = 0, em = 0;
  const char* error = nullptr;
  uint8_t* placeData = loadFileGlyphs(PLACE_FONT_FILE, codes, codeCount, glyphs, count, em, error);
  if (!placeData) return error;
  uint8_t* listData = newShrunkVlw(placeData, glyphs, count, em, LIST_EM);
  if (listData) {
    const VlwFont* place = new (std::nothrow) VlwFont(placeData);
    const VlwFont* list = new (std::nothrow) VlwFont(listData);
    if (place && list) {  // 以後、解放しない
      placeOut = place;
      listOut = list;
      return nullptr;
    }
    delete place;
    delete list;
  }
  heap_caps_free(placeData);
  heap_caps_free(listData);
  return "not enough memory";
}

// ---------- 地点ごとの表示 ----------
struct PlaceLabel {
  const char* text;      // 表示する文字列（地点名か「---」）
  const VlwFont* place;  // 天気画面のフォント
  const VlwFont* list;   // 地点リストのフォント
};
static PlaceLabel placeLabels[PLACE_MAX];

// 地点ごとに、使うフォントを決める。幅が収まらない地点は、表から外す
static void layoutPlaceLabels(const VlwFont* filePlace, const VlwFont* fileList) {
  int kept = 0;
  for (int i = 0; i < placeCount; i++) {
    const Place p = places[i];
    const bool inFile = filePlace && filePlace->covers(p.name);
    const bool shown = inFile || (placeFont.covers(p.name) && listFont.covers(p.name));
    PlaceLabel label = { "---", inFile ? filePlace : &placeFont, inFile ? fileList : &listFont };
    if (!shown) {
      Serial.printf("Location %s: characters not in the font\n", p.name);
    } else if (label.place->width(p.name) > PLACE_WIDTH_MAX || label.list->width(p.name) > PLACE_LIST_WIDTH_MAX) {
      Serial.printf("Location %s ignored (too wide)\n", p.name);
      continue;
    }
    places[kept] = p;
    if (shown) label.text = places[kept].name;
    placeLabels[kept++] = label;
  }
  placeCount = kept;
}

// 地点の表を用意した後に呼ぶ。fsOk は、FATFS をマウントできたか
static void placeFontInit(bool fsOk) {
  const VlwFont* filePlace = nullptr;
  const VlwFont* fileList = nullptr;
  if (!fsOk || !FFat.exists(PLACE_FONT_FILE)) {
    Serial.printf("Font %s not found. Using the built-in font\n", PLACE_FONT_FILE);
  } else {
    const unsigned long startMs = millis();
    const char* error = loadPlaceFont(filePlace, fileList);
    if (error) Serial.printf("Font %s: %s. Using the built-in font\n", PLACE_FONT_FILE, error);
    else Serial.printf("Font %s loaded in %lu ms\n", PLACE_FONT_FILE, millis() - startMs);
  }
  layoutPlaceLabels(filePlace, fileList);
  if (placeCount == 0) {  // すべて幅が収まらなかった
    Serial.println("Using the built-in locations");
    placesUseBuiltin();
    layoutPlaceLabels(nullptr, nullptr);
  }
}

#endif  // PLACE_FONT_H
