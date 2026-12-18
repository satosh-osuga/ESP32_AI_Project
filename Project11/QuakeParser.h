// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef QUAKE_PARSER_H
#define QUAKE_PARSER_H

// P2P地震情報 API（/v2/history?codes=551）の応答を、届いた順に1文字ずつ処理して、地震情報の報を取り出す。
// 大きな地震は1件で約 90KB（震度観測点の一覧）になるので、応答はためず、必要な項目だけを拾って残りは読み飛ばす。
// 項目の順番は決めつけない。途中で切れた応答では、最後まで読めた報だけが reports に入る。

#include <Arduino.h>
#include "Settings.h"

// 津波の有無（domesticTsunami）。TSUNAMI_NONE 以降が、はっきりした情報
enum Tsunami : uint8_t {
  TSUNAMI_UNKNOWN,        // Unknown、値が無い、知らない値
  TSUNAMI_CHECKING,       // Checking
  TSUNAMI_NONE,           // None
  TSUNAMI_NON_EFFECTIVE,  // NonEffective
  TSUNAMI_WATCH,          // Watch
  TSUNAMI_WARNING,        // Warning
};
static const char* const TSUNAMI_NAMES[] = { "Unknown", "Checking", "None", "NonEffective", "Watch", "Warning" };

// 1つの報。不明な項目は -1 か空文字（津波は TSUNAMI_UNKNOWN）
struct QuakeReport {
  char id[40];
  char received[28];  // 報を受け付けた時刻（そのまま文字列で比べて、新旧を決める）
  int64_t time;       // 地震の発生時刻（UNIX 時刻）。0 なら無し
  char name[96];      // 震源地（UTF-8）
  float magnitude;
  int16_t depth;      // km
  int16_t scale;      // 最大震度（10〜70）
  Tsunami tsunami;
};

static const int64_t JST_OFFSET = 9 * 3600;

// 日本時間の "yyyy/MM/dd HH:mm:ss" を UNIX 時刻にする。おかしければ 0
static int64_t parseJst(const char* text) {
  int y, m, d, hour, minute, second;
  if (sscanf(text, "%4d/%2d/%2d %2d:%2d:%2d", &y, &m, &d, &hour, &minute, &second) != 6) return 0;
  if (y < 2000 || m < 1 || m > 12 || d < 1 || d > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
      second < 0 || second > 60) {
    return 0;
  }
  // 3月を年の初めとして、1970年1月1日からの日数を求める
  if (m <= 2) y--;
  const int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1 - 719468;
  return (int64_t)days * 86400 + hour * 3600 + minute * 60 + second - JST_OFFSET;
}

class QuakeParser {
public:
  QuakeReport reports[QUAKE_FETCH_LIMIT];  // 応答の順（新しい順）
  int count = 0;

  // 応答の最初から始める。knownId の報に着いたら、そこから後ろ（前回までに読んだ報）は読まない
  void begin(const char* knownId) {
    strlcpy(known, knownId, sizeof(known));
    count = depth = 0;
    mode = STRUCTURE;
    expect = VALUE;
    finished = broken = false;
  }

  // 続きの n バイトを処理する。もう読む必要が無ければ false
  bool feed(const char* data, size_t n) {
    for (size_t i = 0; i < n && !finished && !broken; i++) step(data[i]);
    return !finished && !broken;
  }

  bool complete() const { return finished; }  // 配列の終わりか、knownId の報まで読めた
  bool failed() const { return broken; }      // JSON として正しくない

private:
  enum Mode : uint8_t { STRUCTURE, STRING, ESCAPE, HEX4, LITERAL };
  enum Expect : uint8_t { VALUE, VALUE_OR_END, KEY, KEY_OR_END, COLON, COMMA_OR_END };
  // 今いる { } や [ ] が何か。OTHER の中身はすべて読み飛ばす
  enum Section : uint8_t { OTHER, LIST, REPORT, EARTHQUAKE, HYPOCENTER };
  static const int DEPTH_MAX = 16;

  char known[sizeof(QuakeReport::id)] = "";
  int depth = 0;
  bool isObject[DEPTH_MAX + 1];
  Section section[DEPTH_MAX + 1];
  Mode mode = STRUCTURE;
  Expect expect = VALUE;
  bool finished = false, broken = false;

  char token[96];          // 読んでいる文字列や数値（name と同じ大きさ）
  size_t tokenLength = 0;
  bool tokenFull = false;  // 入りきらなかった（以後は捨てる）
  char key[24] = "";       // 直前のキー名
  uint32_t hex = 0;        // \uXXXX の値
  int hexDigits = 0;
  uint32_t highSurrogate = 0;

  QuakeReport current;
  int code = 0;

  void step(char c) {
    switch (mode) {
      case STRUCTURE: structure(c); break;
      case STRING: string(c); break;
      case ESCAPE: escape(c); break;
      case HEX4: hexDigit(c); break;
      case LITERAL:
        if (isalnum((uint8_t)c) || c == '-' || c == '+' || c == '.') {
          append(c);
        } else {
          mode = STRUCTURE;
          endToken(false);
          structure(c);
        }
        break;
    }
  }

  void structure(char c) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return;
    if ((expect == VALUE_OR_END && c == ']') || (expect == KEY_OR_END && c == '}')) {
      close(c == '}');
      return;
    }
    switch (expect) {
      case VALUE:
      case VALUE_OR_END:
        if (depth == 0 && c != '[') {  // 全体は配列のはず（エラーの文など）
          broken = true;
        } else if (c == '{' || c == '[') {
          open(c == '{');
        } else if (c == '"') {
          beginString();
        } else if (c == '-' || isalnum((uint8_t)c)) {
          beginToken(LITERAL);
          append(c);
        } else {
          broken = true;
        }
        break;
      case KEY:
      case KEY_OR_END:
        if (c == '"') beginString();
        else broken = true;
        break;
      case COLON:
        if (c == ':') expect = VALUE;
        else broken = true;
        break;
      case COMMA_OR_END:
        if (c == ',') expect = isObject[depth] ? KEY : VALUE;
        else if (c == '}' || c == ']') close(c == '}');
        else broken = true;
        break;
    }
  }

  void open(bool object) {
    if (depth >= DEPTH_MAX) {
      broken = true;
      return;
    }
    Section next = OTHER;
    if (depth == 0) {
      next = LIST;
    } else if (object) {
      if (section[depth] == LIST) next = REPORT;
      else if (section[depth] == REPORT && strcmp(key, "earthquake") == 0) next = EARTHQUAKE;
      else if (section[depth] == EARTHQUAKE && strcmp(key, "hypocenter") == 0) next = HYPOCENTER;
    }
    depth++;
    isObject[depth] = object;
    section[depth] = next;
    expect = object ? KEY_OR_END : VALUE_OR_END;
    if (next == REPORT) {
      memset(&current, 0, sizeof(current));
      current.magnitude = -1;
      current.depth = current.scale = -1;
      code = 0;
    }
  }

  void close(bool object) {
    if (depth == 0 || isObject[depth] != object) {
      broken = true;
      return;
    }
    if (section[depth] == REPORT && code == 551 && current.id[0] && current.time && count < QUAKE_FETCH_LIMIT) {
      reports[count++] = current;
    }
    depth--;
    expect = COMMA_OR_END;
    if (depth == 0) finished = true;
  }

  // ---------- 文字列と数値 ----------
  void beginToken(Mode next) {
    mode = next;
    tokenLength = 0;
    tokenFull = false;
  }

  void beginString() {
    beginToken(STRING);
    highSurrogate = 0;
  }

  void append(char c) {
    if (!tokenFull && tokenLength < sizeof(token) - 1) token[tokenLength++] = c;
    else tokenFull = true;
  }

  // 文字コードを UTF-8 で足す
  void appendCode(uint32_t c) {
    if (c < 0x80) {
      append(c);
      return;
    }
    const int more = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    append((more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | (c >> (more * 6)));
    for (int i = more - 1; i >= 0; i--) append(0x80 | ((c >> (i * 6)) & 0x3F));
  }

  // 組にならなかった上位サロゲートを、不明な文字にする
  void flushSurrogate() {
    if (highSurrogate) appendCode(0xFFFD);
    highSurrogate = 0;
  }

  void string(char c) {
    if (c == '\\') {
      mode = ESCAPE;
      return;
    }
    flushSurrogate();
    if (c == '"') {
      mode = STRUCTURE;
      endToken(true);
    } else if ((uint8_t)c < 0x20) {
      broken = true;
    } else {
      append(c);
    }
  }

  // \ の次の1文字
  void escape(char c) {
    if (c == 'u') {
      mode = HEX4;
      hex = 0;
      hexDigits = 0;
      return;
    }
    flushSurrogate();
    mode = STRING;
    if (c == '"' || c == '\\' || c == '/') append(c);
    else if (c != '\0' && strchr("bfnrt", c)) append(' ');  // 改行などは、表示に使わない
    else broken = true;
  }

  // \u に続く4桁
  void hexDigit(char c) {
    if (!isxdigit((uint8_t)c)) {
      broken = true;
      return;
    }
    hex = (hex << 4) | (uint32_t)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    if (++hexDigits < 4) return;
    mode = STRING;
    const bool high = hex >= 0xD800 && hex <= 0xDBFF, low = hex >= 0xDC00 && hex <= 0xDFFF;
    if (low && highSurrogate) {
      appendCode(0x10000 + ((highSurrogate - 0xD800) << 10) + (hex - 0xDC00));
      highSurrogate = 0;
      return;
    }
    flushSurrogate();
    if (high) highSurrogate = hex;
    else appendCode(low || hex < 0x20 ? 0xFFFD : hex);
  }

  // 入りきらずに途中で切れた、最後の UTF-8 の文字を取り除く
  void trimToken() {
    size_t at = tokenLength;
    while (at > 0 && ((uint8_t)token[at - 1] & 0xC0) == 0x80) at--;
    if (at == 0) return;
    const uint8_t lead = token[at - 1];
    const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (tokenLength - (at - 1) < need) tokenLength = at - 1;
  }

  void endToken(bool isString) {
    if (tokenFull) trimToken();
    token[tokenLength] = '\0';
    if (expect == KEY || expect == KEY_OR_END) {
      strlcpy(key, token, sizeof(key));
      expect = COLON;
      return;
    }
    expect = COMMA_OR_END;
    if (isString) takeString();
    else takeNumber();
  }

  bool at(Section s, const char* name) const { return section[depth] == s && strcmp(key, name) == 0; }

  void takeString() {
    if (at(REPORT, "id")) {
      strlcpy(current.id, token, sizeof(current.id));
      if (known[0] && strcmp(current.id, known) == 0) finished = true;
    } else if (at(REPORT, "time")) {
      strlcpy(current.received, token, sizeof(current.received));
    } else if (at(EARTHQUAKE, "time")) {
      current.time = parseJst(token);
    } else if (at(EARTHQUAKE, "domesticTsunami")) {
      current.tsunami = TSUNAMI_UNKNOWN;
      for (int i = TSUNAMI_UNKNOWN; i <= TSUNAMI_WARNING; i++) {
        if (strcmp(token, TSUNAMI_NAMES[i]) == 0) current.tsunami = (Tsunami)i;
      }
    } else if (at(HYPOCENTER, "name")) {
      strlcpy(current.name, token, sizeof(current.name));
    }
  }

  // 数値、true、false、null。範囲外の値や数値でないものは、不明として扱う
  void takeNumber() {
    const Section s = section[depth];
    if (s != REPORT && s != EARTHQUAKE && s != HYPOCENTER) return;
    char* end = nullptr;
    const double value = strtod(token, &end);
    const bool valid = end != token && *end == '\0';
    if (at(REPORT, "code")) {
      code = valid && value == 551 ? 551 : 0;
    } else if (at(EARTHQUAKE, "maxScale")) {
      current.scale = valid && value >= 10 && value <= 70 ? (int)value : -1;
    } else if (at(HYPOCENTER, "magnitude")) {
      current.magnitude = valid && value >= 0 && value < 12 ? (float)value : -1;
    } else if (at(HYPOCENTER, "depth")) {
      current.depth = valid && value >= 0 && value <= 999 ? (int)value : -1;
    }
  }
};

#endif  // QUAKE_PARSER_H
