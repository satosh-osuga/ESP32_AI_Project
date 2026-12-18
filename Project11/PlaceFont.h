// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef PLACE_FONT_H
#define PLACE_FONT_H

// 地点名のフォント。内蔵フォントは、内蔵の地点の漢字だけ。FATFS に日本語フォント（tools/make_fonts.ps1 で作る
// VLW 形式のファイル。SFTP で置く）があれば、起動時に、地点の表に出てくる文字だけを PSRAM に読み込んで使う。
// ファイルは約 5MB あるので、全体は読み込まず、文字の情報（1文字 28 バイト）だけを順に調べる。
// 地点リストの文字は、同じ文字を縮小して作る。
// ファイルが無い・壊れている・文字が足りない場合は、内蔵フォントを使う。それでも足りない地点は「---」と表示する。

#include <FFat.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <new>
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

// ファイルの文字の大きさの条件。em（漢字の幅）が範囲外なら、ファイルを使わない
static const int FILE_EM_MIN = 30;
static const int FILE_EM_MAX = 44;
static const int FILE_ASCENT_MAX = 44;        // ベースラインより上の画素数の上限。超える文字は、無いものとして扱う
static const int FILE_DESCENT_MAX = 12;       // 同じく下
static const int FILE_GLYPH_MAX = 128;        // 文字の幅・高さ・送り幅の上限。超えたら、ファイルが壊れているとみなす
static const int FILE_COUNT_MAX = 30000;      // 文字数の上限

static const int PLACE_CODES_MAX = PLACE_MAX * PLACE_NAME_UNITS;

struct FileGlyph {
  int32_t code, height, width, advance, top, left;
  uint32_t offset;  // 濃度データの、ファイルの中の位置
};

static int32_t readBig32(const uint8_t* p) {
  return (int32_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]);
}

static void writeBig32(uint8_t* p, int32_t v) {
  p[0] = (uint32_t)v >> 24;
  p[1] = (uint32_t)v >> 16;
  p[2] = (uint32_t)v >> 8;
  p[3] = v;
}

// 地点の表に出てくる文字を、コードの順に重複なく並べる。戻り値は文字数
static int collectPlaceCodes(uint32_t* codes) {
  int count = 0;
  for (int i = 0; i < placeCount; i++) {
    const String name = places[i].name;
    size_t pos = 0;
    while (pos < name.length()) {
      const uint32_t code = VlwFont::nextCode(name, pos);
      int at = 0;
      while (at < count && codes[at] < code) at++;
      if (at < count && codes[at] == code) continue;
      if (count >= PLACE_CODES_MAX) return count;
      memmove(codes + at + 1, codes + at, (count - at) * sizeof(codes[0]));
      codes[at] = code;
      count++;
    }
  }
  return count;
}

// 文字の情報を順に読んで、ファイル全体が壊れていないか調べながら、codes にある文字を glyphs に集める。
// 失敗したら理由を返す（成功なら nullptr）
static const char* scanFontFile(File& f, const uint32_t* codes, int codeCount, FileGlyph* glyphs, int& found, int& em) {
  static const int BATCH = 128;  // 1回に読む文字数
  const size_t size = f.size();
  uint8_t header[24];
  if (size < sizeof(header) || f.read(header, sizeof(header)) != sizeof(header)) return "broken file";
  const int32_t count = readBig32(header);
  em = readBig32(header + 8);
  if (count < 1 || count > FILE_COUNT_MAX || readBig32(header + 4) != 11) return "broken file";
  if (em < FILE_EM_MIN || em > FILE_EM_MAX) return "unsupported size";
  uint64_t offset = sizeof(header) + (uint64_t)count * 28;
  if (offset > size) return "broken file";

  uint8_t* batch = (uint8_t*)malloc(BATCH * 28);
  if (!batch) return "not enough memory";
  const char* error = nullptr;
  int32_t previous = -1;
  int next = 0;  // codes の、次に探す文字
  found = 0;
  for (int i = 0; i < count && !error; i += BATCH) {
    const int n = min(BATCH, (int)count - i);
    if (f.read(batch, n * 28) != (size_t)n * 28) {
      error = "read failed";
      break;
    }
    for (int k = 0; k < n; k++) {
      const uint8_t* p = batch + k * 28;
      const FileGlyph g = { readBig32(p), readBig32(p + 4), readBig32(p + 8), readBig32(p + 12),
                            readBig32(p + 16), readBig32(p + 20), (uint32_t)offset };
      if (g.code <= previous || g.height < 0 || g.height > FILE_GLYPH_MAX || g.width < 0 || g.width > FILE_GLYPH_MAX ||
          g.advance < 0 || g.advance > FILE_GLYPH_MAX || g.top < -FILE_GLYPH_MAX || g.top > FILE_GLYPH_MAX ||
          g.left < -FILE_GLYPH_MAX || g.left > FILE_GLYPH_MAX) {
        error = "broken file";
        break;
      }
      previous = g.code;
      offset += (uint32_t)(g.width * g.height);
      if (offset > size) {  // コピーが途中のファイルなど
        error = "broken file";
        break;
      }
      while (next < codeCount && codes[next] < (uint32_t)g.code) next++;
      if (next < codeCount && codes[next] == (uint32_t)g.code &&
          g.top <= FILE_ASCENT_MAX && g.height - g.top <= FILE_DESCENT_MAX) {
        glyphs[found++] = g;
      }
    }
  }
  free(batch);
  if (!error && offset != size) error = "broken file";
  if (!error && found == 0) error = "no characters to use";
  return error;
}

// VLW 形式のデータの入れ物を PSRAM に確保し、ヘッダーと文字の情報を書く。濃度データは、後で続きに入れる
static uint8_t* newVlwData(const FileGlyph* glyphs, int count, int em) {
  size_t size = 24 + (size_t)count * 28;
  for (int i = 0; i < count; i++) size += glyphs[i].width * glyphs[i].height;
  uint8_t* data = (uint8_t*)heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!data) return nullptr;
  writeBig32(data, count);
  writeBig32(data + 4, 11);
  writeBig32(data + 8, em);
  for (int i = 0; i < count; i++) {
    const FileGlyph& g = glyphs[i];
    const int32_t fields[] = { g.code, g.height, g.width, g.advance, g.top, g.left };
    for (int k = 0; k < 6; k++) writeBig32(data + 24 + i * 28 + k * 4, fields[k]);
  }
  return data;
}

// src を scale 倍に縮小したときの、文字の大きさと位置
static FileGlyph shrunkGlyph(const FileGlyph& src, float scale) {
  FileGlyph g = src;
  g.advance = lroundf(src.advance * scale);
  if (src.width == 0 || src.height == 0) {
    g.width = g.height = 0;
    return g;
  }
  g.left = (int32_t)floorf(src.left * scale);
  g.width = (int32_t)ceilf((src.left + src.width) * scale) - g.left;
  g.top = (int32_t)ceilf(src.top * scale);
  g.height = g.top - (int32_t)floorf((src.top - src.height) * scale);
  return g;
}

// 面積平均で縮小する。文字の原点とベースラインを基準に、縮小後の1画素に重なる元の画素を、重なる面積で平均する
static void shrinkBitmap(const FileGlyph& src, const uint8_t* in, const FileGlyph& dst, uint8_t* out, float scale) {
  const float step = 1.0f / scale;  // 縮小後の1画素の、元の画素での長さ
  for (int y = 0; y < dst.height; y++) {
    const float top = src.top - (dst.top - y) * step, bottom = top + step;
    for (int x = 0; x < dst.width; x++) {
      const float left = (dst.left + x) * step - src.left, right = left + step;
      float sum = 0;
      for (int sy = max(0, (int)floorf(top)); sy < src.height && sy < bottom; sy++) {
        const float h = min(bottom, sy + 1.0f) - max(top, (float)sy);
        if (h <= 0) continue;
        for (int sx = max(0, (int)floorf(left)); sx < src.width && sx < right; sx++) {
          const float w = min(right, sx + 1.0f) - max(left, (float)sx);
          if (w > 0) sum += w * h * in[sy * src.width + sx];
        }
      }
      out[y * dst.width + x] = (uint8_t)constrain((int)lroundf(sum * scale * scale), 0, 255);
    }
  }
}

// ファイルから地点の表の文字を読み込み、天気画面用と地点リスト用のフォントを作る。失敗したら理由を返す（成功なら nullptr）
static const char* loadPlaceFont(const VlwFont*& placeOut, const VlwFont*& listOut) {
  static uint32_t codes[PLACE_CODES_MAX];
  static FileGlyph glyphs[PLACE_CODES_MAX], shrunk[PLACE_CODES_MAX];
  File f = FFat.open(PLACE_FONT_FILE, "r");
  if (!f || f.isDirectory()) return "cannot open";
  int count = 0, em = 0;
  const char* error = scanFontFile(f, codes, collectPlaceCodes(codes), glyphs, count, em);
  if (error) return error;

  const float scale = (float)LIST_EM / em;
  for (int i = 0; i < count; i++) shrunk[i] = shrunkGlyph(glyphs[i], scale);
  uint8_t* placeData = newVlwData(glyphs, count, em);
  uint8_t* listData = newVlwData(shrunk, count, LIST_EM);
  if (!placeData || !listData) error = "not enough PSRAM";

  size_t placeAt = 24 + (size_t)count * 28, listAt = placeAt;
  for (int i = 0; i < count && !error; i++) {
    const size_t bytes = glyphs[i].width * glyphs[i].height;
    if (bytes == 0) continue;
    if (!f.seek(glyphs[i].offset) || f.read(placeData + placeAt, bytes) != bytes) {
      error = "read failed";
      break;
    }
    shrinkBitmap(glyphs[i], placeData + placeAt, shrunk[i], listData + listAt, scale);
    placeAt += bytes;
    listAt += shrunk[i].width * shrunk[i].height;
  }
  if (!error) {
    const VlwFont* place = new (std::nothrow) VlwFont(placeData);
    const VlwFont* list = new (std::nothrow) VlwFont(listData);
    if (place && list) {  // 以後、解放しない
      placeOut = place;
      listOut = list;
      return nullptr;
    }
    delete place;
    delete list;
    error = "not enough memory";
  }
  heap_caps_free(placeData);
  heap_caps_free(listData);
  return error;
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
