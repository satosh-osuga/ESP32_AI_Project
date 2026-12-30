// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef KIFU_TEXT_H
#define KIFU_TEXT_H

// 棋譜の文字列（KIF 形式、UTF-8、改行は CRLF）とファイル名の検査。Arduino の機能に依存しない

#include <time.h>
#include "Match.h"

const size_t KIFU_NAME_MAX = 32;  // 拡張子を含む長さ

// 英数字と _ だけの名前に、小文字の .txt が付いたものだけを認める。/ や .. は通らない
static bool kifuNameOk(const char* name, size_t length) {
  if (length < 5 || length > KIFU_NAME_MAX || memcmp(name + length - 4, ".txt", 4) != 0) return false;
  for (size_t i = 0; i < length - 4; i++) {
    const char c = name[i];
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_')) return false;
  }
  return true;
}

// 今の対局（Match.h の game）を1行ずつ write(文字列, 長さ) に渡す。start と end は、時刻が分からないとき nullptr
template <typename F>
static void kifuText(const char* result, int winner, const char* reason, const struct tm* start, const struct tm* end, F write) {
  static const char* const COLS[] = { "９", "８", "７", "６", "５", "４", "３", "２", "１" };
  static const char* const ROWS[] = { "一", "二", "三", "四", "五", "六", "七", "八", "九" };
  static const char* const PIECES[] = { "", "歩", "香", "桂", "銀", "金", "角", "飛", "玉", "と", "成香", "成桂", "成銀", "", "馬", "竜" };
  static const char* const KINDS[] = { "人", "ESP32-S3", "ESP32" };
  char line[160];
  auto add = [&](const char* format, auto... args) { write(line, (size_t)snprintf(line, sizeof(line), format, args...)); };
  auto addTime = [&](const char* label, const struct tm* t) {
    if (t) add("%s：%04d/%02d/%02d %02d:%02d:%02d\r\n", label, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);
  };

  add("%s\r\n", "#KIF version=2.0 encoding=UTF-8");
  addTime("開始日時", start);
  addTime("終了日時", end);
  add("%s\r\n", "手合割：平手");
  add("先手：%s\r\n", KINDS[kinds[0]]);
  add("後手：%s\r\n", KINDS[kinds[1]]);
  add("%s\r\n", "手数----指手---------消費時間--");
  if (kinds[0] != KIND_HUMAN || kinds[1] != KIND_HUMAN) add("*考慮時間：%u秒\r\n", (unsigned)(thinkMs / 1000));

  static Game replay;  // 駒の種類を知るために、最初から並べ直す
  gameInit(replay);
  Position& p = replay.pos;
  int last = 0;
  for (int i = 0; i < game.count; i++) {
    const Move m = game.moves[i];
    const int to = moveTo(m), from = moveFrom(m);
    const char* col = to == last ? "同" : COLS[colOf(to)];
    const char* row = to == last ? "　" : ROWS[rowOf(to)];
    if (m & MOVE_DROP) {
      add("%4d %s%s%s打\r\n", i + 1, col, row, PIECES[from]);
    } else {
      add("%4d %s%s%s%s(%d%d)\r\n", i + 1, col, row, PIECES[p.sq[from] & 15], m & MOVE_PROMOTE ? "成" : "", 9 - colOf(from), rowOf(from) + 1);
    }
    Undo u;
    doMove(p, m, u);
    last = to;
  }
  add("%4d %s\r\n", game.count + 1, result);
  if (strcmp(result, reason) != 0) add("*%s\r\n", reason);
  if (winner < 0) {
    add("まで%d手で%s\r\n", game.count, result);
  } else {
    add("まで%d手で%sの勝ち\r\n", game.count, winner == 0 ? "先手" : "後手");
  }
}

#endif  // KIFU_TEXT_H
