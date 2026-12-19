// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef FILE_FONT_H
#define FILE_FONT_H

// FATFS の日本語フォント（VLW 形式のファイル。SFTP で置く）から、必要な文字だけを PSRAM に読み込み、大きさを変える。
// ファイルは約 4MB あるので、全体は読み込まず、文字の情報（1文字 28 バイト）だけを順に調べる。
// 読み込むたびにファイル全体の大きさを確かめるので、コピーの途中や壊れたファイルは使わない。

#include <FFat.h>
#include <esp_heap_caps.h>
#include <math.h>
#include "VlwFont.h"

// ファイルの文字の大きさの条件。em（漢字の幅）が範囲外なら、ファイルを使わない
static const int FILE_EM_MIN = 16;
static const int FILE_EM_MAX = 44;
static const int FILE_ASCENT_MAX = 44;        // ベースラインより上の画素数の上限。超える文字は、無いものとして扱う
static const int FILE_DESCENT_MAX = 12;       // 同じく下
static const int FILE_GLYPH_MAX = 128;        // 文字の幅・高さ・送り幅の上限。超えたら、ファイルが壊れているとみなす
static const int FILE_COUNT_MAX = 30000;      // 文字数の上限
static const size_t FONT_DATA_MAX = 512 * 1024;  // 1つのフォントが使うメモリの上限

struct FileGlyph {
  int32_t code, height, width, advance, top, left;
  uint32_t offset;  // 濃度データの、ファイルか読み込んだデータの中の位置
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

// text に出てくる文字を、コードの順に重複なく codes に足す（count は今の文字数、戻り値は足した後の文字数）
static int addCodes(const String& text, uint32_t* codes, int count, int capacity) {
  size_t pos = 0;
  while (pos < text.length()) {
    const uint32_t code = VlwFont::nextCode(text, pos);
    int at = 0;
    while (at < count && codes[at] < code) at++;
    if (at < count && codes[at] == code) continue;
    if (count >= capacity) return count;
    memmove(codes + at + 1, codes + at, (count - at) * sizeof(codes[0]));
    codes[at] = code;
    count++;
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
  if (size > FONT_DATA_MAX) return nullptr;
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

// src を scale 倍にしたときの、文字の大きさと位置
static FileGlyph scaledGlyph(const FileGlyph& src, float scale) {
  FileGlyph g = src;
  g.advance = lroundf(src.advance * scale);
  if (src.width == 0 || src.height == 0) {
    g.width = g.height = 0;
    return g;
  }
  const float pad = scale > 1 ? 0.5f : 0;  // 拡大では、補間で元の画素の半分だけ外側まで広がる
  g.left = (int32_t)floorf((src.left - pad) * scale);
  g.width = (int32_t)ceilf((src.left + src.width + pad) * scale) - g.left;
  g.top = (int32_t)ceilf((src.top + pad) * scale);
  g.height = g.top - (int32_t)floorf((src.top - src.height - pad) * scale);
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

// 拡大する。文字の原点とベースラインを基準に、元の濃度を双線形で補間し、ぼけないように、倍率に応じて輪郭の濃度の差を強める
static void enlargeBitmap(const FileGlyph& src, const uint8_t* in, const FileGlyph& dst, uint8_t* out, float scale) {
  const float step = 1.0f / scale;
  const auto pixel = [&](int x, int y) { return x < 0 || y < 0 || x >= src.width || y >= src.height ? 0.0f : (float)in[y * src.width + x]; };
  for (int y = 0; y < dst.height; y++) {
    const float v = src.top - (dst.top - y - 0.5f) * step - 0.5f;
    const int y0 = (int)floorf(v);
    const float fy = v - y0;
    for (int x = 0; x < dst.width; x++) {
      const float u = (dst.left + x + 0.5f) * step - src.left - 0.5f;
      const int x0 = (int)floorf(u);
      const float fx = u - x0;
      const float upper = pixel(x0, y0) * (1 - fx) + pixel(x0 + 1, y0) * fx;
      const float lower = pixel(x0, y0 + 1) * (1 - fx) + pixel(x0 + 1, y0 + 1) * fx;
      const float a = (upper * (1 - fy) + lower * fy) / 255;
      const float sharp = min((a - 0.45f) * scale + 0.5f, a * 2);  // 倍率が 1 に近いときも、濃度 0 の所は 0 のままにする
      out[y * dst.width + x] = (uint8_t)constrain((int)lroundf(sharp * 255), 0, 255);
    }
  }
}

// 読み込んだ文字のうち、codes（昇順）にあるものを out に選ぶ。戻り値は、選んだ数
static int chooseGlyphs(const FileGlyph* glyphs, int count, const uint32_t* codes, int codeCount, FileGlyph* out) {
  int chosen = 0;
  for (int i = 0, k = 0; i < count; i++) {
    while (k < codeCount && codes[k] < (uint32_t)glyphs[i].code) k++;
    if (k < codeCount && codes[k] == (uint32_t)glyphs[i].code) out[chosen++] = glyphs[i];
  }
  return chosen;
}

// 読み込んだデータ（src は使う文字の情報、em は文字の大きさ）から、大きさ newEm のデータを作る。メモリが足りなければ nullptr
static uint8_t* newScaledVlw(const uint8_t* data, const FileGlyph* src, int count, int em, int newEm) {
  const float scale = (float)newEm / em;
  FileGlyph* scaled = (FileGlyph*)malloc(max(count, 1) * sizeof(FileGlyph));
  if (!scaled) return nullptr;
  for (int i = 0; i < count; i++) scaled[i] = newEm == em ? src[i] : scaledGlyph(src[i], scale);
  uint8_t* out = newVlwData(scaled, count, newEm);
  size_t to = 24 + (size_t)count * 28;
  for (int i = 0; i < count && out; i++) {
    const uint8_t* in = data + src[i].offset;
    const size_t bytes = scaled[i].width * scaled[i].height;
    if (newEm == em) memcpy(out + to, in, bytes);
    else if (newEm > em) enlargeBitmap(src[i], in, scaled[i], out + to, scale);
    else shrinkBitmap(src[i], in, scaled[i], out + to, scale);
    to += bytes;
  }
  free(scaled);
  return out;
}

// ファイルから codes（昇順）の文字を読み込み、VLW 形式のデータを作る。見つかった文字の情報を glyphs（codeCount 個ぶん）と count に、
// 濃度データの位置は、読み込んだデータの中の位置にして、文字の大きさを em に入れる。失敗したら nullptr を返し、理由を error に入れる。データは heap_caps_free で解放する
static uint8_t* loadFileGlyphs(const char* path, const uint32_t* codes, int codeCount, FileGlyph* glyphs, int& count, int& em,
                               const char*& error) {
  File f = FFat.open(path, "r");
  if (!f || f.isDirectory()) {
    error = "cannot open";
    return nullptr;
  }
  error = scanFontFile(f, codes, codeCount, glyphs, count, em);
  if (error) return nullptr;
  uint8_t* data = newVlwData(glyphs, count, em);
  if (!data) {
    error = "not enough PSRAM";
    return nullptr;
  }
  size_t at = 24 + (size_t)count * 28;
  for (int i = 0; i < count; i++) {
    const size_t bytes = glyphs[i].width * glyphs[i].height;
    const uint32_t from = glyphs[i].offset;
    glyphs[i].offset = at;
    if (bytes == 0) continue;
    if (!f.seek(from) || f.read(data + at, bytes) != bytes) {
      error = "read failed";
      heap_caps_free(data);
      return nullptr;
    }
    at += bytes;
  }
  return data;
}

#endif  // FILE_FONT_H
