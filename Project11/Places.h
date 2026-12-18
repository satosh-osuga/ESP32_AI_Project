// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef PLACES_H
#define PLACES_H

// 地点の表。FATFS の /locations.txt（SFTP で置ける）から、起動時に1回だけ読み込む。
// 有効な行が無いときは、内蔵の表（Settings.h の LOCATIONS）を使う。
// シリアルには、緯度・経度を出さない。

#include <FFat.h>
#include <math.h>
#include "Settings.h"
#include "VlwFont.h"

static const int PLACE_NAME_UNITS = 12;   // 地点名の長さの上限（全角 6 文字。半角は 0.5 文字と数える）

struct Place {
  char name[PLACE_NAME_UNITS * 3 + 4];    // UTF-8
  float latitude, longitude;
};
static Place places[PLACE_MAX];
static int placeCount = 0;

// 地点名から番号を探す。無ければ -1
static int placeIndex(const String& name) {
  for (int i = 0; i < placeCount; i++) {
    if (name == places[i].name) return i;
  }
  return -1;
}

// 内蔵の表を使う
static void placesUseBuiltin() {
  placeCount = 0;
  for (const Location& l : LOCATIONS) {
    if (placeCount >= PLACE_MAX) break;
    Place& p = places[placeCount++];
    strlcpy(p.name, l.name, sizeof(p.name));
    p.latitude = l.latitude;
    p.longitude = l.longitude;
  }
}

// 地点名として使えるか（UTF-8 として正しく、長すぎない）
static bool validPlaceName(const String& name) {
  int units = 0;
  size_t pos = 0;
  while (pos < name.length()) {
    const uint32_t code = VlwFont::nextCode(name, pos);
    if (code < 0x20 || code == 0x7F || code == 0xFFFD) return false;  // 制御文字、UTF-8 以外の文字コードのファイル
    units += code < 0x1100 || (code >= 0xFF61 && code <= 0xFFDC) ? 1 : 2;
  }
  return units > 0 && units <= PLACE_NAME_UNITS;
}

// 緯度・経度を読む。数値だけの文字列で、絶対値が limit 以下のときだけ true
static bool readDegrees(String text, float limit, float& out) {
  text.trim();
  if (text.length() == 0 || strspn(text.c_str(), "+-.0123456789") != text.length()) return false;
  char* end = nullptr;
  out = strtof(text.c_str(), &end);
  return *end == '\0' && fabsf(out) <= limit;
}

// 1行を読む。「地点名,緯度,経度」でなければ false
static bool parsePlace(const String& line, Place& out) {
  const int first = line.indexOf(',');
  const int second = first < 0 ? -1 : line.indexOf(',', first + 1);
  if (second < 0) return false;
  String name = line.substring(0, first);
  name.trim();
  if (!validPlaceName(name) || name.length() >= sizeof(out.name)) return false;
  if (!readDegrees(line.substring(first + 1, second), 90, out.latitude)) return false;
  if (!readDegrees(line.substring(second + 1), 180, out.longitude)) return false;
  strlcpy(out.name, name.c_str(), sizeof(out.name));
  return true;
}

// ファイル1行分を処理して、表に足す
static void addPlaceLine(String line, int number, bool tooLong) {
  if (number == 1 && line.startsWith("\xEF\xBB\xBF")) line.remove(0, 3);  // BOM
  line.trim();
  if (line.length() == 0 || line[0] == '#') return;
  Place p;
  if (tooLong || !parsePlace(line, p)) {
    Serial.printf("%s: line %d ignored (invalid)\n", LOCATIONS_FILE, number);
  } else if (placeIndex(p.name) >= 0) {
    Serial.printf("%s: line %d ignored (same name)\n", LOCATIONS_FILE, number);
  } else if (placeCount >= PLACE_MAX) {
    Serial.printf("%s: line %d ignored (too many)\n", LOCATIONS_FILE, number);
  } else {
    places[placeCount++] = p;
  }
}

static void readPlaces(File& f) {
  static const size_t MAX_BYTES = 16384;  // 読むファイルの大きさの上限
  static const size_t MAX_LINE = 250;     // これより長い行は、コメント以外は誤りとする
  uint8_t buffer[256];
  String line;
  bool tooLong = false;
  int number = 1;
  for (size_t total = 0; total < MAX_BYTES;) {
    const size_t n = f.read(buffer, sizeof(buffer));
    if (n == 0 || n > sizeof(buffer)) break;
    total += n;
    for (size_t i = 0; i < n; i++) {
      if (buffer[i] == '\n') {
        addPlaceLine(line, number++, tooLong);
        line = "";
        tooLong = false;
      } else if (line.length() < MAX_LINE) {
        line += (char)buffer[i];
      } else {
        tooLong = true;
      }
    }
  }
  addPlaceLine(line, number, tooLong);  // 改行で終わっていない最後の行
}

// 内蔵の表の地点を、書き方の説明を付けて書き出す
static void createPlacesFile() {
  File f = FFat.open(LOCATIONS_FILE, "w");
  if (!f) {
    Serial.printf("Failed to write %s\n", LOCATIONS_FILE);
    return;
  }
  String text =
      "# 天気を表示する地点の一覧（本体を再起動すると反映される）\r\n"
      "#\r\n"
      "# 1行に1地点を「地点名,緯度,経度」の形で書く。区切りは半角のカンマ。\r\n"
      "# 例: 横浜,35.4437,139.6380\r\n"
      "#\r\n"
      "# ・地点名は全角 6 文字まで（半角は 12 文字まで）。同じ名前は使えない\r\n"
      "# ・緯度と経度は、度を小数で書く。南緯と西経はマイナスにする\r\n"
      "# ・10 地点まで。それより後の行は無視する\r\n"
      "# ・空行と、# で始まる行は無視する\r\n"
      "# ・文字コードは UTF-8 で保存する\r\n"
      "# ・内蔵のフォントに無い漢字は、日本語フォント NotoSansJP42.vlw を同じ場所に置くと表示できる\r\n"
      "\r\n";
  for (const Location& l : LOCATIONS) {
    char coordinates[40];
    snprintf(coordinates, sizeof(coordinates), ",%.4f,%.4f\r\n", l.latitude, l.longitude);
    text += String(l.name) + coordinates;
  }
  const bool ok = f.print(text) == text.length();
  f.close();
  if (ok) {
    Serial.printf("%s created\n", LOCATIONS_FILE);
  } else {
    FFat.remove(LOCATIONS_FILE);  // 途中までのファイルを残さない
    Serial.printf("Failed to write %s\n", LOCATIONS_FILE);
  }
}

// 地点の表を用意する。fsOk は、FATFS をマウントできたか
static void placesInit(bool fsOk) {
  if (fsOk && FFat.exists(LOCATIONS_FILE)) {
    File f = FFat.open(LOCATIONS_FILE, "r");
    if (f && !f.isDirectory()) readPlaces(f);
    f.close();
    Serial.printf("%s: %d locations\n", LOCATIONS_FILE, placeCount);
  } else if (fsOk) {
    createPlacesFile();
  }
  if (placeCount == 0) {
    Serial.println("Using the built-in locations");
    placesUseBuiltin();
  }
}

#endif  // PLACES_H
