// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef VLW_FONT_H
#define VLW_FONT_H

// VLW形式（Processing / TFT_eSPI のスムーズフォント）の配列を、drawPixel を持つ描画先（TFT_eSPI のスプライト、Arduino_GFX の Arduino_Canvas など）に描画する。
// Project9/VlwFont.h の写し。Project11 では、字間と背景色を指定して描く drawOn と、描く範囲を求める inkBounds、ベースラインの位置 baseline を加えた。
// 形式（数値はビッグエンディアンの32bit）:
//   ヘッダー24バイト: 文字数, 版, サイズ, 予約, ascent, descent
//   文字ごとに28バイト: コード, 高さ, 幅, 送り幅, 上端（ベースラインからの高さ）, 左端のずれ, 予約
//   続けて、文字順に1画素1バイトの濃度データ（幅×高さ）
// 濃度は黒の背景に対して合成する。
// 文字の多いフォントは、buildIndex で作る索引を渡すと二分探索で文字を探す（文字コードの順に並んでいること）。

#include <Arduino.h>

class VlwFont {
public:
  // spaceWidth は空白の幅（0 なら文字の高さから決める）。等幅フォントでは文字の幅を指定する。
  // offsets は buildIndex で作る索引（無ければ、先頭から順に探す）
  explicit VlwFont(const uint8_t* data, int spaceWidth = 0, const uint32_t* offsets = nullptr)
      : data(data), count(read32(data, 0)), spaceWidth(spaceWidth), offsets(offsets) {
    // 行の高さは、実際の文字の上端と下端から求める
    for (int i = 0; i < count; i++) {
      Glyph g = glyphAt(i);
      if (g.code <= 0x20 || g.code == 0x7F) continue;  // 空白・制御文字の寸法はダミー値
      ascent = max(ascent, g.top);
      descent = max(descent, g.height - g.top);
    }
  }

  int height() const { return ascent + descent; }

  // 上端からベースラインまでの高さ（大きさの違うフォントの、文字の高さを揃えるときに使う）
  int baseline() const { return ascent; }

  // ファイルから読んだデータ（size バイト）の文字数。ヘッダーがおかしければ 0
  static int glyphCount(const uint8_t* data, size_t size) {
    if (size < 24) return 0;
    const int32_t n = read32(data, 0);
    return n > 0 && (size_t)n <= (size - 24) / 28 ? n : 0;
  }

  // データが壊れていないか調べながら、各文字の濃度データの位置を offsets（文字数ぶん）に入れる。
  // 文字コードが昇順でない、寸法が範囲外、全体の大きさが合わない（コピーが途中など）場合は false
  static bool buildIndex(const uint8_t* data, size_t size, uint32_t* offsets, int maxAscent, int maxDescent) {
    const int n = glyphCount(data, size);
    if (!n) return false;
    size_t offset = 24 + (size_t)n * 28;
    int32_t previous = -1;
    for (int i = 0; i < n; i++) {
      const size_t at = 24 + (size_t)i * 28;
      const int32_t code = read32(data, at), h = read32(data, at + 4), w = read32(data, at + 8);
      const int32_t adv = read32(data, at + 12), top = read32(data, at + 16), left = read32(data, at + 20);
      if (code <= previous || h < 0 || h > 64 || w < 0 || w > 64 || adv < 0 || adv > 64 || left < -64 || left > 64) return false;
      if (h && (top > maxAscent || h - top > maxDescent || top < -64)) return false;
      previous = code;
      offsets[i] = offset;
      offset += (size_t)w * h;
      if (offset > size) return false;
    }
    return offset == size;
  }

  // すべての文字がこのフォントにあるか（空白は常に描ける）
  bool covers(const String& s) const {
    size_t pos = 0;
    while (pos < s.length()) {
      uint32_t code = nextCode(s, pos);
      Glyph g;
      if (code != ' ' && !find(code, g)) return false;
    }
    return true;
  }

  int width(const String& s) const {
    int w = 0;
    size_t pos = 0;
    while (pos < s.length()) w += advance(nextCode(s, pos));
    return w;
  }

  // (x, y) を左上として1行を描く
  template <class Gfx>
  void draw(Gfx* gfx, const String& s, int x, int y, uint16_t color) const {
    forEachPixel(s, x, y, [&](int px, int py, uint8_t alpha) { gfx->drawPixel(px, py, blend(color, alpha)); });
  }

  // 背景色 bg の上に1行を描く（縁は bg と混ぜる）。spacing は文字と文字の間に足す隙間（画素）
  template <class Gfx>
  void drawOn(Gfx* gfx, const String& s, int x, int y, uint16_t color, uint16_t bg, int spacing = 0) const {
    forEachPixel(s, x, y, [&](int px, int py, uint8_t alpha) { gfx->drawPixel(px, py, mix(color, bg, alpha)); },
                 spacing);
  }

  // (0, 0) を左上として描いたときに、濃度が0でない画素が占める範囲（right, bottom は含まない）。
  // 描く画素が無ければ false
  bool inkBounds(const String& s, int spacing, int& left, int& top, int& right, int& bottom) const {
    bool found = false;
    forEachPixel(s, 0, 0, [&](int px, int py, uint8_t) {
      if (!found) {
        left = right = px;
        top = bottom = py;
        found = true;
      }
      left = min(left, px);
      top = min(top, py);
      right = max(right, px + 1);
      bottom = max(bottom, py + 1);
    }, spacing);
    return found;
  }

  // フチ（幅1画素、outline色）を付けて1行を描く。背景が何色でもよい
  template <class Gfx>
  void drawOutlined(Gfx* gfx, const String& s, int x, int y, uint16_t color, uint16_t outline) const {
    // 1回目：文字の濃い部分の周りをフチの色で塗る
    forEachPixel(s, x, y, [&](int px, int py, uint8_t alpha) {
      if (alpha < 96) return;
      for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) gfx->drawPixel(px + dx, py + dy, outline);
      }
    });
    // 2回目：その上に文字を重ねる（縁はフチの色と混ぜる）
    forEachPixel(s, x, y, [&](int px, int py, uint8_t alpha) {
      if (alpha >= 24) gfx->drawPixel(px, py, mix(color, outline, alpha));
    });
  }

  // maxWidth で折り返して最大 lines 行を描く。入りきらなければ末尾を「...」にする
  template <class Gfx>
  void drawWrapped(Gfx* gfx, const String& s, int x, int y, int maxWidth, int lines, int lineGap,
                   uint16_t color) const {
    size_t pos = 0;
    for (int i = 0; i < lines && pos < s.length(); i++) {
      bool last = i == lines - 1;
      size_t end = fit(s, pos, maxWidth);
      String line = s.substring(pos, end);
      if (last && end < s.length()) line = s.substring(pos, fit(s, pos, maxWidth - width("..."))) + "...";
      draw(gfx, line, x, y + i * (height() + lineGap), color);
      pos = end;
    }
  }

  // UTF-8の1文字を取り出して pos を進める。不正なバイトは U+FFFD
  static uint32_t nextCode(const String& s, size_t& pos) {
    uint8_t c = (uint8_t)s[pos++];
    if (c < 0x80) return c;
    int more = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
    if (!more) return 0xFFFD;
    uint32_t code = c & (0x3F >> more);
    for (int i = 0; i < more; i++) {
      if (pos >= s.length() || ((uint8_t)s[pos] & 0xC0) != 0x80) return 0xFFFD;
      code = (code << 6) | ((uint8_t)s[pos++] & 0x3F);
    }
    return code;
  }

private:
  struct Glyph {
    uint32_t code;
    int height, width, advance, top, left;
    size_t offset;
  };

  const uint8_t* data;
  int count;
  int spaceWidth;
  const uint32_t* offsets;
  int ascent = 0;
  int descent = 0;

  // (x, y) を左上とした1行の、濃度が0でない画素ごとに plot(x, y, 濃度) を呼ぶ
  template <class Plot>
  void forEachPixel(const String& s, int x, int y, Plot plot, int spacing = 0) const {
    size_t pos = 0;
    int previous = 0;  // 直前の文字の送り幅
    while (pos < s.length()) {
      uint32_t code = nextCode(s, pos);
      Glyph g;
      if (code != ' ' && find(code, g)) {
        // 分離した濁点・半濁点は、直前の文字の位置に重ねる
        int origin = code == 0x3099 || code == 0x309A ? x - previous : x;
        const uint8_t* bitmap = data + g.offset;
        for (int row = 0; row < g.height; row++) {
          for (int col = 0; col < g.width; col++) {
            uint8_t alpha = pgm_read_byte(bitmap + row * g.width + col);
            if (alpha) plot(origin + g.left + col, y + ascent - g.top + row, alpha);
          }
        }
      }
      previous = advance(code);
      x += previous + spacing;
    }
  }

  // 濃度 alpha で fg を bg に重ねた色（RGB565）
  static uint16_t mix(uint16_t fg, uint16_t bg, uint8_t alpha) {
    const int inv = 255 - alpha;
    uint32_t r = (((fg >> 11) & 0x1F) * alpha + ((bg >> 11) & 0x1F) * inv) / 255;
    uint32_t g = (((fg >> 5) & 0x3F) * alpha + ((bg >> 5) & 0x3F) * inv) / 255;
    uint32_t b = ((fg & 0x1F) * alpha + (bg & 0x1F) * inv) / 255;
    return (r << 11) | (g << 5) | b;
  }

  int32_t read32(size_t at) const { return read32(data, at); }

  static int32_t read32(const uint8_t* data, size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v = (v << 8) | pgm_read_byte(data + at + i);
    return (int32_t)v;
  }

  // 文字の情報（濃度データの位置 offset は find で求める）
  Glyph glyphAt(int i) const {
    size_t at = 24 + (size_t)i * 28;
    return { (uint32_t)read32(at), (int)read32(at + 4), (int)read32(at + 8), (int)read32(at + 12),
             (int)read32(at + 16), (int)read32(at + 20), 0 };
  }

  bool find(uint32_t code, Glyph& out) const {
    if (offsets) {  // 二分探索
      int low = 0, high = count - 1;
      while (low <= high) {
        const int mid = (low + high) / 2;
        const uint32_t c = (uint32_t)read32(24 + (size_t)mid * 28);
        if (c == code) {
          out = glyphAt(mid);
          out.offset = offsets[mid];
          return true;
        }
        if (c < code) low = mid + 1;
        else high = mid - 1;
      }
      return false;
    }
    size_t offset = 24 + (size_t)count * 28;
    for (int i = 0; i < count; i++) {
      Glyph g = glyphAt(i);
      if (g.code == code) {
        g.offset = offset;
        out = g;
        return true;
      }
      offset += (size_t)g.width * g.height;
    }
    return false;
  }

  int advance(uint32_t code) const {
    Glyph g;
    if (code != ' ' && find(code, g)) return g.advance;
    return spaceWidth ? spaceWidth : height() * 2 / 7;  // 空白（フォントに含まれないことがある）
  }

  // start から maxWidth に収まる範囲の終わり（バイト位置）。最低1文字は進める
  size_t fit(const String& s, size_t start, int maxWidth) const {
    size_t pos = start;
    int w = 0;
    while (pos < s.length()) {
      size_t next = pos;
      w += advance(nextCode(s, next));
      if (w > maxWidth && pos > start) break;
      pos = next;
    }
    return pos;
  }

  // RGB565の色を黒の背景に濃度 alpha で重ねた色
  static uint16_t blend(uint16_t color, uint8_t alpha) {
    uint32_t r = ((color >> 11) & 0x1F) * alpha / 255;
    uint32_t g = ((color >> 5) & 0x3F) * alpha / 255;
    uint32_t b = (color & 0x1F) * alpha / 255;
    return (r << 11) | (g << 5) | b;
  }
};

#endif  // VLW_FONT_H
