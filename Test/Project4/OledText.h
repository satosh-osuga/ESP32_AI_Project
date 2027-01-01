// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef OLED_TEXT_H
#define OLED_TEXT_H

// 曲名（UTF-8）を、OLED に表示できる ASCII の文字だけにする。
// 動作の確認は、このファイルの最後の static_assert（コンパイル時だけ。本体では動かない）で行う。

#include <stddef.h>
#include <stdint.h>

static constexpr bool textContains(const char* set, char c) {
  for (; *set; set++) if (*set == c) return true;
  return false;
}

// 16進の1文字の値（16進でなければ -1）
static constexpr int textHexValue(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// in を ASCII にして out（size バイト。1以上）に入れる。percentEncoded なら %XX を戻す。英字か数字が残れば true
// 全角の英数字・記号は半角にし、そのほかの ASCII 以外は捨てる。捨てた後に残る空白・区切り・空のかっこも取り除く
static constexpr bool titleToAscii(const char* in, bool percentEncoded, char* out, size_t size) {
  constexpr const char* SEPARATORS = " -_,:;/|&";
  size_t n = 0;
  uint32_t code = 0;
  int need = 0;  // UTF-8 の続きのバイト数
  while (*in && n + 1 < size) {
    uint8_t byte = (uint8_t)*in++;
    if (percentEncoded && byte == '%' && textHexValue(in[0]) >= 0 && textHexValue(in[1]) >= 0) {
      byte = (uint8_t)(textHexValue(in[0]) * 16 + textHexValue(in[1]));
      in += 2;
    }
    if ((byte & 0xC0) == 0x80) {
      if (need == 0) continue;
      code = code << 6 | (byte & 0x3F);
      if (--need > 0) continue;
    } else if (byte >= 0xC0) {
      need = byte >= 0xF0 ? 3 : byte >= 0xE0 ? 2 : 1;
      code = byte & (0x3F >> need);
      continue;
    } else {
      need = 0;
      code = byte;
    }

    if (code >= 0xFF01 && code <= 0xFF5E) code -= 0xFEE0;
    else if (code == 0x3000) code = ' ';
    else if (code == 0x2013 || code == 0x2014) code = '-';
    if (code < 0x20 || code > 0x7E) continue;
    const char c = (char)code;

    const char open = c == ')' ? '(' : c == ']' ? '[' : c == '}' ? '{' : 0;
    if (open) {
      while (n > 0 && textContains(SEPARATORS, out[n - 1])) n--;
      if (n > 0 && out[n - 1] == open) { n--; continue; }
    } else if (textContains(SEPARATORS, c)) {
      if (n == 0 || textContains("([{", out[n - 1])) continue;
      if (c == ' ' && out[n - 1] == ' ') continue;
      if (c == '-' && n >= 2 && out[n - 1] == ' ' && out[n - 2] == '-') continue;  // 「01 - 歌手 - Title」の間が抜けたとき
    }
    out[n++] = c;
  }
  while (n > 0 && textContains(SEPARATORS, out[n - 1])) n--;
  out[n] = '\0';

  for (size_t i = 0; i < n; i++) {
    if ((out[i] >= '0' && out[i] <= '9') || ((out[i] | 0x20) >= 'a' && (out[i] | 0x20) <= 'z')) return true;
  }
  return false;
}

// ---------- 確認（コンパイル時） ----------
// expected が nullptr なら、英数字が残らないことを確かめる
template <size_t SIZE = 64>
static constexpr bool titleAsciiIs(const char* in, const char* expected, bool percentEncoded = false) {
  char out[SIZE] = {};
  if (!titleToAscii(in, percentEncoded, out, SIZE)) return !expected;
  if (!expected) return false;
  size_t i = 0;
  while (out[i] && out[i] == expected[i]) i++;
  return out[i] == expected[i];
}
static_assert(titleAsciiIs("駅 – 竹内まりや   Smooth Bossa Nova 再REMIX AIカバー", "Smooth Bossa Nova REMIX AI"));
static_assert(titleAsciiIs("時(instrumental)", "(instrumental)"));
static_assert(titleAsciiIs("ピンクダイヤモンド", nullptr));
static_assert(titleAsciiIs("ZARD (1997)", "ZARD (1997)"));
static_assert(titleAsciiIs("Finish!!", "Finish!!"));
static_assert(titleAsciiIs("", nullptr));
static_assert(titleAsciiIs("Abc\xE9\xA7", "Abc"));          // UTF-8 の途中で終わる
static_assert(titleAsciiIs("\xE9" "Abc\x80", "Abc"));       // 続きのバイトが無い、余分にある
static_assert(titleAsciiIs("ＡＢＣ　（１２）", "ABC (12)"));
static_assert(titleAsciiIs("Love（ 愛・恋 ） Song [歌]", "Love Song"));
static_assert(titleAsciiIs("01 - 歌手 - Title (Live 版)", "01 - Title (Live)"));
static_assert(titleAsciiIs("My%20Song%20%E9%A7%85%2", "My Song %2", true));
static_assert(titleAsciiIs("100%20", "100%20"));
static_assert(titleAsciiIs<5>("abcdefgh", "abcd"));         // out に入る分だけ

#endif  // OLED_TEXT_H
