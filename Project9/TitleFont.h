// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef TITLE_FONT_H
#define TITLE_FONT_H

// 曲名のフォント。内蔵フォントは英数字とひらがなだけ。FATFS に日本語フォント（tools/make_title_font.ps1 で作る
// VLW 形式のファイル。SFTP でコピーする）があれば、起動時に PSRAM へ読み込んで、そちらを使う。
// 無い・壊れている・PSRAM が足りない場合は、内蔵フォントのまま動く。
// 読み込みは低優先度のタスクで行い、起動を待たせない（終わるまでの間は内蔵フォントで表示する）。

#include <Arduino.h>
#include <FFat.h>
#include <atomic>
#include <esp_heap_caps.h>
#include "VlwFont.h"
#include "Latin_Hiragana_24.h"

static const char* const TITLE_FONT_FILE = "/NotoSansJP24.vlw";
static const size_t TITLE_FONT_MAX_BYTES = 6 * 1024 * 1024;
static const size_t TITLE_FONT_PSRAM_RESERVE = 2 * 1024 * 1024;  // 読み込んだ後に、再生などのために残す PSRAM
static const size_t TITLE_FONT_READ_CHUNK = 32 * 1024;
static const int TITLE_FONT_MAX_ASCENT = 22;  // 1行目に収まる大きさ（下の線は、文字の上端から30px）
static const int TITLE_FONT_MAX_DESCENT = 7;

static const VlwFont titleFontBuiltin(Latin_Hiragana_24);
static std::atomic<const VlwFont*> titleFontExternal{nullptr};  // 読み込みが終わったら設定する

// 曲名に使うフォント
static const VlwFont& titleFont() {
  const VlwFont* font = titleFontExternal.load();
  return font ? *font : titleFontBuiltin;
}

// ファイルを PSRAM へ読み込む。失敗したら理由を返す（成功なら nullptr）
static const char* titleFontLoad() {
  File f = FFat.open(TITLE_FONT_FILE, "r");
  if (!f || f.isDirectory()) return "cannot open";
  const size_t size = f.size();
  if (size < 24 || size > TITLE_FONT_MAX_BYTES) return "invalid size";
  if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < size + TITLE_FONT_PSRAM_RESERVE) return "not enough PSRAM";
  uint8_t* data = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!data) return "not enough PSRAM";

  const char* error = nullptr;
  for (size_t done = 0; done < size && !error;) {
    const size_t want = min(TITLE_FONT_READ_CHUNK, size - done);
    if (f.read(data + done, want) != want) error = "read failed";
    done += want;
    vTaskDelay(1);  // 他の処理に時間を譲る
  }
  f.close();

  uint32_t* offsets = nullptr;
  if (!error) {
    const int count = VlwFont::glyphCount(data, size);
    if (!count) error = "broken file";
    else if (!(offsets = (uint32_t*)heap_caps_malloc(count * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)))
      error = "not enough PSRAM";
    else if (!VlwFont::buildIndex(data, size, offsets, TITLE_FONT_MAX_ASCENT, TITLE_FONT_MAX_DESCENT))
      error = "broken file";
  }
  if (!error) {
    const VlwFont* font = new (std::nothrow) VlwFont(data, 0, offsets);
    if (font) {
      titleFontExternal.store(font);  // 以後、解放しない
      return nullptr;
    }
    error = "not enough memory";
  }
  heap_caps_free(offsets);
  heap_caps_free(data);
  return error;
}

static void titleFontTask(void*) {
  const unsigned long startMs = millis();
  const char* error = titleFontLoad();
  if (error) Serial.printf("Title font %s: %s. Using the built-in font\n", TITLE_FONT_FILE, error);
  else Serial.printf("Title font %s loaded in %lu ms\n", TITLE_FONT_FILE, millis() - startMs);
  vTaskDelete(nullptr);
}

// FATFSをマウントした後に呼ぶ
void titleFontInit() {
  if (!FFat.exists(TITLE_FONT_FILE)) {
    Serial.printf("Title font %s not found. Using the built-in font\n", TITLE_FONT_FILE);
    return;
  }
  if (xTaskCreatePinnedToCore(titleFontTask, "font", 6144, nullptr, 1, nullptr, 0) != pdPASS) {
    Serial.println("Title font: cannot start the loading task");
  }
}

// かな code に濁点（U+3099）か半濁点（U+309A）を合成した文字。合成できなければ 0
static uint32_t composeKana(uint32_t code, uint32_t mark) {
  const bool katakana = code >= 0x30A1 && code <= 0x30FE;
  const uint32_t h = katakana ? code - 0x60 : code;  // ひらがなの位置にそろえて調べる
  const bool haRow = h >= 0x306F && h <= 0x307B && (h - 0x306F) % 3 == 0;  // はひふへほ
  if (mark == 0x309A) return haRow ? code + 2 : 0;
  if (haRow) return code + 1;
  if (h >= 0x304B && h <= 0x3061 && (h - 0x304B) % 2 == 0) return code + 1;  // か〜ち
  if (h == 0x3064 || h == 0x3066 || h == 0x3068 || h == 0x309D) return code + 1;  // つてと、繰り返し記号
  if (h == 0x3046) return katakana ? 0x30F4 : 0x3094;  // ゔ・ヴ
  if (code >= 0x30EF && code <= 0x30F2) return code + 8;  // ヷヸヹヺ
  return 0;
}

// UTF-8の1文字を s の末尾に足す（U+FFFF まで）
static void appendUtf8(String& s, uint32_t code) {
  s += (char)(0xE0 | (code >> 12));
  s += (char)(0x80 | ((code >> 6) & 0x3F));
  s += (char)(0x80 | (code & 0x3F));
}

// 分かれた濁点・半濁点（NFD。Mac や iPhone で付けたファイル名など）を、1文字にまとめる
static String composeVoicedKana(const String& s) {
  if (s.indexOf("゙") < 0 && s.indexOf("゚") < 0) return s;
  String out;
  out.reserve(s.length());
  size_t pos = 0, lastStart = 0;
  uint32_t last = 0;  // 直前の文字
  while (pos < s.length()) {
    const size_t start = pos;
    const uint32_t code = VlwFont::nextCode(s, pos);
    if (code == 0x3099 || code == 0x309A) {
      const uint32_t composed = composeKana(last, code);
      if (composed) {
        out.remove(lastStart);
        appendUtf8(out, composed);
        last = 0;
        continue;
      }
    }
    lastStart = out.length();
    last = code;
    out += s.substring(start, pos);
  }
  return out;
}

#endif  // TITLE_FONT_H
