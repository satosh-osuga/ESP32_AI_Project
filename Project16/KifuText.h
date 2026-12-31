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

// ---------- 書式（保存と検査で共通） ----------
static const char* const KIF_VERSION = "#KIF version=2.0 encoding=UTF-8";
static const char* const KIF_HANDICAP = "手合割：平手";
static const char* const KIF_COLUMNS = "手数----指手---------消費時間--";
static const char* const KIF_TIME = "%s%04d/%02d/%02d %02d:%02d:%02d\r\n";
static const char* const KIF_PLAYER = "%s：%s\r\n";
static const char* const KIF_THINK = "*思考時間：%g秒\r\n";
static const char* const KIF_THINK_OLD = "*考慮時間：%d秒\r\n";  // 前の版が保存した棋譜
static const char* const KIF_RESULT = "%4d %s\r\n";
static const char* const KIF_TIME_LABELS[] = { "開始日時：", "終了日時：" };
static const char* const KIF_SIDES[] = { "先手", "後手" };
static const char* const KIF_KINDS[] = { "人", "ESP32-S3", "ESP32" };

static Game kifuGame;  // 棋譜を最初から並べ直す局面。対局の game とは別

static const char* kifuCol(int to, int last) {
  static const char* const COLS[] = { "９", "８", "７", "６", "５", "４", "３", "２", "１" };
  return to == last ? "同" : COLS[colOf(to)];
}

static const char* kifuRow(int to, int last) {
  static const char* const ROWS[] = { "一", "二", "三", "四", "五", "六", "七", "八", "九" };
  return to == last ? "　" : ROWS[rowOf(to)];
}

// 指し手の1行を line(書式, 値...) に渡す。p は指す前の局面、last は前の手の移動先
template <typename F>
static void kifuMove(int number, const Position& p, Move m, int last, F line) {
  static const char* const PIECES[] = { "", "歩", "香", "桂", "銀", "金", "角", "飛", "玉", "と", "成香", "成桂", "成銀", "", "馬", "竜" };
  const int to = moveTo(m), from = moveFrom(m);
  const char* col = kifuCol(to, last);
  const char* row = kifuRow(to, last);
  if (m & MOVE_DROP) {
    line("%4d %s%s%s打\r\n", number, col, row, PIECES[from]);
  } else {
    line("%4d %s%s%s%s(%d%d)\r\n", number, col, row, PIECES[p.sq[from] & 15], m & MOVE_PROMOTE ? "成" : "", 9 - colOf(from), rowOf(from) + 1);
  }
}

// 結果の行より後
template <typename F>
static void kifuTail(int count, const Ending& e, F line) {
  if (strcmp(e.result, e.reason) != 0) line("*%s\r\n", e.reason);
  if (e.winner < 0) {
    line("まで%d手で%s\r\n", count, e.result);
  } else {
    line("まで%d手で%sの勝ち\r\n", count, KIF_SIDES[e.winner]);
  }
}

// ---------- 保存 ----------
// 今の対局（Match.h の game）を1行ずつ write(文字列, 長さ) に渡す。start と end は、時刻が分からないとき nullptr
template <typename F>
static void kifuText(const char* result, int winner, const char* reason, const struct tm* start, const struct tm* end, F write) {
  char line[160];
  auto add = [&](const char* format, auto... args) { write(line, (size_t)snprintf(line, sizeof(line), format, args...)); };
  auto addTime = [&](const char* label, const struct tm* t) {
    if (t) add(KIF_TIME, label, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);
  };

  add("%s\r\n", KIF_VERSION);
  addTime(KIF_TIME_LABELS[0], start);
  addTime(KIF_TIME_LABELS[1], end);
  add("%s\r\n", KIF_HANDICAP);
  for (int i = 0; i < 2; i++) add(KIF_PLAYER, KIF_SIDES[i], KIF_KINDS[kinds[i]]);
  add("%s\r\n", KIF_COLUMNS);
  if (kinds[0] != KIND_HUMAN || kinds[1] != KIND_HUMAN) add(KIF_THINK, thinkMs / 1000.0);

  gameInit(kifuGame);  // 駒の種類を知るために、最初から並べ直す
  int last = 0;
  for (int i = 0; i < game.count; i++) {
    const Move m = game.moves[i];
    kifuMove(i + 1, kifuGame.pos, m, last, add);
    Undo u;
    doMove(kifuGame.pos, m, u);
    last = moveTo(m);
  }
  add(KIF_RESULT, game.count + 1, result);
  kifuTail(game.count, { winner, reason, result }, add);
}

// ---------- 検査 ----------
// 保存と同じ書式で、その場所に書かれるはずの行を作り、1バイトずつ比べる。上の kifuText が書いた棋譜だけが通る

struct KifuRecord {
  int line;           // エラーのある行。行に関係なければ 0
  Kind kinds[2];
  char times[2][20];  // 開始と終了の日時。無ければ空
  Ending ending;
};                    // 指し手は kifuGame に残る

struct KifuReader {
  const char* p;      // 次の行。最後に '\0' がある
  int line;

  // 次の行が同じなら進む
  template <typename... A>
  bool take(const char* format, A... args) {
    char text[160];
    const int n = snprintf(text, sizeof(text), format, args...);
    if (strncmp(p, text, n) != 0) return false;
    p += n;
    line++;
    return true;
  }
};

static bool kifuTakeTime(KifuReader& r, const char* label, char* text, time_t& at) {
  const char* stamp = r.p + strlen(label);
  struct tm t = {};
  if (strncmp(r.p, label, strlen(label)) != 0) return false;
  if (sscanf(stamp, "%4d/%2d/%2d %2d:%2d:%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return false;
  if (!r.take(KIF_TIME, label, t.tm_year, t.tm_mon, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec)) return false;
  memcpy(text, stamp, 19);
  t.tm_year -= 1900;
  t.tm_mon--;
  struct tm real = t;  // 2月30日などは、mktime が別の日に直す
  at = mktime(&real);
  if (at >= 0 && real.tm_mon == t.tm_mon && real.tm_mday == t.tm_mday && real.tm_hour == t.tm_hour && real.tm_min == t.tm_min && real.tm_sec == t.tm_sec) return true;
  r.line--;
  return false;
}

static bool kifuTakeThink(KifuReader& r) {
  for (const uint32_t ms : THINK_TIMES_MS) {
    if (r.take(KIF_THINK, ms / 1000.0)) return true;
  }
  for (int seconds = 1; seconds <= 10; seconds++) {
    if (r.take(KIF_THINK_OLD, seconds)) return true;
  }
  return false;
}

// 棋譜を最後まで調べる。text[size] は '\0'。正しければ nullptr、そうでなければ理由を返す（JSON で特別な意味になる文字は使わない）
static const char* kifuCheck(const char* text, size_t size, KifuRecord& k) {
  if (size == 0) return "ファイルが空です";
  KifuReader r = { text, 1 };
  auto fail = [&](const char* reason) {
    k.line = r.line;
    return memchr(r.p, '\n', text + size - r.p) ? reason : "ファイルが途中で切れています";
  };

  if (!r.take("%s\r\n", KIF_VERSION)) return fail("先頭の行が正しくありません");
  if (strncmp(r.p, KIF_HANDICAP, strlen(KIF_HANDICAP)) != 0) {  // 時刻が分からないときの棋譜には、日時が無い
    time_t at[2];
    for (int i = 0; i < 2; i++) {
      if (!kifuTakeTime(r, KIF_TIME_LABELS[i], k.times[i], at[i])) return fail("日時か手合割の行が正しくありません");
    }
    if (at[1] < at[0]) {
      k.line = r.line - 1;
      return "終了日時が開始日時より前です";
    }
  }
  if (!r.take("%s\r\n", KIF_HANDICAP)) return fail("手合割の行が正しくありません");
  for (int i = 0; i < 2; i++) {
    int kind = 0;
    while (kind < KIND_COUNT && !r.take(KIF_PLAYER, KIF_SIDES[i], KIF_KINDS[kind])) kind++;
    if (kind == KIND_COUNT) return fail("対局者の行が正しくありません");
    k.kinds[i] = (Kind)kind;
  }
  if (!r.take("%s\r\n", KIF_COLUMNS)) return fail("指し手の見出しの行が正しくありません");
  if ((k.kinds[0] != KIND_HUMAN || k.kinds[1] != KIND_HUMAN) && !kifuTakeThink(r)) return fail("思考時間の行が正しくありません");

  Game& g = kifuGame;
  gameInit(g);
  int last = 0;
  while (true) {
    Ending endings[2] = { { g.pos.side ^ 1, "投了", "投了" }, { -1, "中断", "中断" } };  // 終局していない局面で書かれる結果
    const bool over = gameEnding(g, endings[0]);
    for (int i = 0; i < (over ? 1 : 2); i++) {
      if (!r.take(KIF_RESULT, g.count + 1, endings[i].result)) continue;
      k.ending = endings[i];
      bool ok = true;
      kifuTail(g.count, k.ending, [&](auto... args) { ok = ok && r.take(args...); });
      if (!ok) return fail("最後の行の手数か勝敗が、指し手と合いません");
      if (r.p == text + size) return nullptr;
      k.line = r.line;
      return "棋譜の後に余分なデータがあります";
    }

    char number[8];
    const int digits = snprintf(number, sizeof(number), "%4d ", g.count + 1);
    if (strncmp(r.p, number, digits) != 0) return fail("手の番号が正しくありません");
    if (over) return fail("終局した局面の後に、別の手か結果があります");
    const char* body = r.p + digits;
    for (const char* word : { "詰み", "千日手", "反則勝ち", "反則負け", "持将棋" }) {
      if (strncmp(body, word, strlen(word)) == 0) return fail("書かれた結果が、局面と合いません");
    }

    Move move = 0;
    forEachMove(g.pos, GEN_ALL, [&](Move m) {
      // 行の文字列を作るのは遅いので、移動先が同じ手だけを比べる
      if (strncmp(body, kifuCol(moveTo(m), last), 3) != 0 || strncmp(body + 3, kifuRow(moveTo(m), last), 3) != 0) return false;
      kifuMove(g.count + 1, g.pos, m, last, [&](auto... args) {
        if (r.take(args...)) move = m;
      });
      return move != 0;
    });
    if (!move) return fail("指せない手か、書式の間違いです");
    Undo u;
    if (!tryMove(g, move, u)) {
      k.line = r.line - 1;
      return "反則の手です（王手放置か打ち歩詰め）";
    }
    last = moveTo(move);
  }
}

#endif  // KIFU_TEXT_H
