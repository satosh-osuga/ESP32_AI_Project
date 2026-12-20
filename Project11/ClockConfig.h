// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef CLOCK_CONFIG_H
#define CLOCK_CONFIG_H

// 画面の設定ファイル。FATFS の /ClockConfig.txt（SFTP で置ける）から、起動時に1回だけ読み込む。
// 「項目=値」を1行に1つ書く。項目は DimSec（減光するまでの秒数）だけ。
// 無ければ、書き方の説明を付けて作る。あるファイルは書き換えない。

#include <FFat.h>
#include "Settings.h"

static const uint32_t DIM_SEC_MAX = 86400;  // DimSec の上限（24時間）

static unsigned long dimMs = DIM_MS;        // 操作が無い時間がこれを超えたら減光（0 なら減光しない）

// 秒数を読む。数字だけの文字列で、0〜DIM_SEC_MAX のときだけ true
static bool parseDimSec(const String& text, uint32_t& out) {
  if (text.length() == 0) return false;
  uint32_t value = 0;
  for (size_t i = 0; i < text.length(); i++) {
    if (text[i] < '0' || text[i] > '9') return false;
    value = value * 10 + (text[i] - '0');
    if (value > DIM_SEC_MAX) return false;
  }
  out = value;
  return true;
}

// ファイルの内容 text から DimSec を読む。読めたら nullptr、読めなければ理由を返す。同じ項目が2つあれば、後の行を使う
static const char* parseClockConfig(const String& text, uint32_t& dimSec) {
  const char* error = "DimSec not found";
  const int length = text.length();
  int start = text.startsWith("\xEF\xBB\xBF") ? 3 : 0;  // BOM
  while (start < length) {
    int end = text.indexOf('\n', start);
    if (end < 0) end = length;
    String line = text.substring(start, end);
    start = end + 1;
    line.trim();
    if (line.length() == 0 || line[0] == '#') continue;
    const int equal = line.indexOf('=');
    if (equal < 0) continue;
    String key = line.substring(0, equal);
    String value = line.substring(equal + 1);
    key.trim();
    value.trim();
    if (!key.equalsIgnoreCase("DimSec")) continue;
    error = parseDimSec(value, dimSec) ? nullptr : "DimSec is invalid (0-86400)";
  }
  return error;
}

// ファイルを読む。読めなければ理由を返す
static const char* readClockConfig(uint32_t& dimSec) {
  static const size_t MAX_BYTES = 4096;  // ファイルの大きさの上限
  File f = FFat.open(CLOCK_CONFIG_FILE, "r");
  if (!f || f.isDirectory()) {
    f.close();
    return "cannot open";
  }
  const size_t size = f.size();
  if (size > MAX_BYTES) {
    f.close();
    return "file is too large";
  }
  String text;
  text.reserve(size);
  uint8_t buffer[256];
  size_t total = 0;
  while (total < size) {
    const size_t n = f.read(buffer, min(sizeof(buffer), size - total));
    if (n == 0 || n > sizeof(buffer)) break;
    for (size_t i = 0; i < n; i++) text += (char)buffer[i];
    total += n;
  }
  f.close();
  return total == size ? parseClockConfig(text, dimSec) : "read failed";
}

// 初期値を、書き方の説明を付けて書き出す
static void createClockConfig() {
  const String text = String(
      "# 時計・天気の画面の設定（本体を再起動すると反映される）\r\n"
      "#\r\n"
      "# 「項目=値」を1行に1つ書く。空行と、# で始まる行は無視する。\r\n"
      "# 文字コードは UTF-8 で保存する。\r\n"
      "\r\n"
      "# DimSec: ボタンの操作が無いときに、画面を暗くするまでの秒数（0〜86400 の整数）。\r\n"
      "#         0 にすると、暗くしない。\r\n"
      "DimSec=") + String(DIM_MS / 1000) + "\r\n";
  File f = FFat.open(CLOCK_CONFIG_FILE, "w");
  const bool opened = f;
  const bool ok = opened && f.print(text) == text.length();
  f.close();
  if (ok) {
    Serial.printf("%s created\n", CLOCK_CONFIG_FILE);
  } else {
    if (opened) FFat.remove(CLOCK_CONFIG_FILE);  // 途中までのファイルを残さない
    Serial.printf("Failed to write %s\n", CLOCK_CONFIG_FILE);
  }
}

// 設定を用意する。fsOk は、FATFS をマウントできたか
static void clockConfigInit(bool fsOk) {
  dimMs = DIM_MS;
  if (fsOk && FFat.exists(CLOCK_CONFIG_FILE)) {
    uint32_t dimSec = 0;
    const char* error = readClockConfig(dimSec);
    if (error) Serial.printf("%s: %s. Using the default\n", CLOCK_CONFIG_FILE, error);
    else dimMs = dimSec * 1000UL;
  } else if (fsOk) {
    createClockConfig();
  }
  if (dimMs > 0) Serial.printf("Dim: %lu s\n", dimMs / 1000);
  else Serial.println("Dim: off");
}

#endif  // CLOCK_CONFIG_H
