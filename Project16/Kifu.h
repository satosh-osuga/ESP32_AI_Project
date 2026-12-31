// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef KIFU_H
#define KIFU_H

// 棋譜の保存（FATFS の /kifu/）と時刻同期（親だけ）。全部を loop() から使う
//
// FATFS には別のプログラムのファイルが残っているので、フォーマットはせず、/kifu/ と /sound/（KomaSound.h）の外には触らない

#include <Arduino.h>
#include <FFat.h>
#include <esp_sntp.h>
#include "config.h"
#include "KifuText.h"

static const char* const KIFU_DIR = "/kifu";
static const char* const KIFU_TEMP = "/kifu/saving.tmp";  // .txt ではないので、一覧に出ない
const size_t KIFU_SPACE = 32 * 1024;                      // 空きがこれより少なければ保存しない。1局は最大でも約 11KB と、フォルダの分
const time_t CLOCK_VALID = 1767225600;                    // 2026-01-01。これより前なら、時刻がまだ取れていない
const size_t KIFU_SIZE_MAX = 16 * 1024;                   // これより大きいファイルは、調べずに断る
static const char* const KIFU_NOT_MOUNTED = "FATFS を開けません";

static bool kifuMounted = false;

static void kifuBegin() {
  kifuMounted = FFat.begin(false);
  if (kifuMounted) FFat.remove(KIFU_TEMP);  // 保存の途中で電源が切れたときの残り
  Serial.printf("kifu: FATFS %s\n", kifuMounted ? "OK" : "mount failed");
}

static void startNtp() {
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  configTzTime(NTP_TIMEZONE, NTP_SERVER1, NTP_SERVER2);
}

static String kifuPath(const String& name) {
  return String(KIFU_DIR) + "/" + name;
}

// 保存した棋譜を開く。名前が正しくない、または無ければ、空の File
static File kifuOpen(const String& name) {
  if (!kifuMounted || !kifuNameOk(name.c_str(), name.length())) return File();
  File file = FFat.open(kifuPath(name));
  return file && !file.isDirectory() ? file : File();
}

// まだ使っていない名前。now は、時刻が分からないとき nullptr
static String kifuNewPath(const struct tm* now) {
  char name[KIFU_NAME_MAX + 1];
  if (now) {
    char stamp[20];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", now);
    String path = kifuPath(String(stamp) + ".txt");
    for (int n = 2; n < 100 && FFat.exists(path); n++) {
      snprintf(name, sizeof(name), "%s_%d.txt", stamp, n);
      path = kifuPath(name);
    }
    return path;
  }
  int last = 0;
  File dir = FFat.open(KIFU_DIR);
  for (String path = dir.getNextFileName(); path.length() > 0; path = dir.getNextFileName()) {
    int number;
    if (sscanf(path.c_str(), "/kifu/notime_%6d", &number) == 1 && number > last) last = number;
  }
  snprintf(name, sizeof(name), "notime_%04d.txt", last + 1);
  return kifuPath(name);
}

// 一時ファイルに全部書き、長さを確かめてから名前を変える。できないときは理由を返す
static const char* kifuStore(const char* result, int winner, const char* reason) {
  if (!kifuMounted) return KIFU_NOT_MOUNTED;
  if (FFat.freeBytes() < KIFU_SPACE) return "空き容量が足りません";
  if (!FFat.mkdir(KIFU_DIR)) return "kifu フォルダを作れません";
  File file = FFat.open(KIFU_TEMP, "w");
  if (!file) return "ファイルを作れません";

  struct tm startTm, endTm;
  const time_t now = time(nullptr);
  const time_t start = now - (time_t)((millis() - startMs) / 1000);  // 対局の途中で時刻が取れたときも、開始の時刻が分かる
  const bool clockOk = now >= CLOCK_VALID;
  localtime_r(&start, &startTm);
  localtime_r(&now, &endTm);

  size_t length = 0;
  bool ok = true;
  kifuText(result, winner, reason, clockOk ? &startTm : nullptr, clockOk ? &endTm : nullptr, [&](const char* text, size_t size) {
    ok = ok && file.write((const uint8_t*)text, size) == size;
    length += size;
  });
  file.close();
  file = FFat.open(KIFU_TEMP);  // close のときの書き込みの失敗は、長さでしか分からない
  ok = ok && file && file.size() == length;
  file.close();

  const String path = ok ? kifuNewPath(clockOk ? &endTm : nullptr) : String();
  if (!ok || !FFat.rename(KIFU_TEMP, path)) {  // 同じ名前があれば rename は失敗するので、上書きしない
    FFat.remove(KIFU_TEMP);
    return "書き込みに失敗しました";
  }
  Serial.printf("kifu: %s %u bytes\n", path.c_str(), (unsigned)length);
  return nullptr;
}

static void saveKifu(const char* result, int winner, const char* reason) {
  const unsigned long beginMs = millis();
  const char* error = kifuStore(result, winner, reason);
  if (!error) saves++;
  saveError = error ? error : "";
  Serial.printf("kifu: %s (%lu ms)\n", error ? error : "saved", millis() - beginMs);
}

// 保存した棋譜を調べる。できないとき、正しくないときは理由を返す
static const char* kifuLoad(File& file, KifuRecord& k) {
  const size_t size = file.size();
  if (size > KIFU_SIZE_MAX) return "ファイルが大きすぎます";
  char* text = (char*)malloc(size + 1);  // 4KB を超えるときは PSRAM に取られる
  if (!text) return "メモリが足りません";
  const char* error = "ファイルを読めません";
  if (file.read((uint8_t*)text, size) == size) {
    text[size] = '\0';
    error = kifuCheck(text, size, k);
  }
  free(text);
  return error;
}

#endif  // KIFU_H
