// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MATCH_H
#define MATCH_H

// 対局の進行と審判（親の loop() だけが使う）。Arduino の機能に依存しない
//
// 思考の依頼には毎回新しい番号を付け、番号の違う返事は捨てる。投了、待った、新規対局、一時停止で局面が変わっても、古い手は入らない

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "Ai.h"

const uint32_t REPLY_MARGIN_MS = 2000;  // 思考時間を過ぎてから、返事を待つ時間
const uint32_t THINK_TIMES_MS[] = { 300, 1000, 3000, 5000, 10000, 30000 };  // 選べる思考時間

enum Kind : uint8_t { KIND_HUMAN, KIND_S3, KIND_ESP32, KIND_COUNT };
enum Phase : uint8_t { PHASE_READY, PHASE_PLAY, PHASE_PAUSED, PHASE_OVER };

static void sendJob(Kind kind, const Job& job);  // 思考の依頼を送る。Master.h で定義する
// 終わった対局（game）を棋譜に残す。1局につき1回だけ呼ぶ。result は KIF 形式の結果の語。Kifu.h で定義する
static void saveKifu(const char* result, int winner, const char* reason);

static Game game;
static Phase phase = PHASE_READY;
static Kind kinds[2] = { KIND_HUMAN, KIND_S3 };  // 先手、後手
static uint32_t thinkMs = 3000;
static char message[128] = "";                   // 一時停止の理由、対局の結果
static uint32_t revision = 0;                    // 局面が変わるたびに増える。画面が古いままの操作を断る
static bool childConnected = false;
static uint32_t startMs = 0;                     // 対局を始めた時刻
static uint32_t saves = 0;                       // 棋譜を保存した回数。画面が一覧を読み直す合図
static const char* saveError = "";               // 直近の保存ができなかった理由

static Reply lastReply[2];                       // 両側の直近の思考（depth が 0 なら無し）
static uint32_t seq = 0;
static bool requested = false;                   // 今の局面を依頼して、返事を待っている
static bool retried = false;                     // 今の局面は、もう1回だけの再要求をした
static uint32_t requestMs = 0;

static Kind turnKind() {
  return kinds[game.pos.side];
}

static bool childMissing() {
  return !childConnected && (kinds[0] == KIND_ESP32 || kinds[1] == KIND_ESP32);
}

// 合法手を list に並べて、数を返す
static int legalMoves(Game& g, Move* list) {
  int count = 0;
  forEachMove(g.pos, GEN_ALL, [&](Move m) {
    Undo u;
    if (tryMove(g, m, u)) {
      takeBack(g, u);
      list[count++] = m;
    }
    return false;
  });
  return count;
}

// 待っている返事を無効にする
static void dropRequest() {
  seq++;
  requested = false;
  retried = false;
}

static void pauseMatch(const char* reason) {
  dropRequest();
  phase = PHASE_PAUSED;
  snprintf(message, sizeof(message), "%s", reason);
}

static void finishMatch(int winner, const char* reason, const char* result) {
  dropRequest();
  phase = PHASE_OVER;
  snprintf(message, sizeof(message), "%s（%d手、%s）", winner < 0 ? "引き分け" : winner == 0 ? "先手の勝ち" : "後手の勝ち", game.count, reason);
  if (game.count > 0) saveKifu(result, winner, reason);
}

struct Ending {
  int winner;                                    // 0 先手、1 後手、-1 引き分け
  const char* reason;
  const char* result;                            // KIF 形式の結果の語
};

// 今の局面で対局が終わるか。終わるときは e に結果を入れる
static bool gameEnding(Game& g, Ending& e) {
  const int side = g.pos.side;
  const Repetition result = repetition(g, 3);
  const bool canMove = forEachMove(g.pos, GEN_ALL, [&](Move m) {
    Undo u;
    if (!tryMove(g, m, u)) return false;
    takeBack(g, u);
    return true;
  });
  if (!canMove) {
    e = { side ^ 1, g.check[g.count] ? "詰み" : "指せる手なし", "詰み" };
  } else if (result == REP_DRAW) {
    e = { -1, "千日手", "千日手" };
  } else if (result != REP_NONE) {
    e = { result == REP_WIN ? side : side ^ 1, "連続王手の千日手", result == REP_WIN ? "反則勝ち" : "反則負け" };
  } else if (g.count >= MAX_MOVES) {
    e = { -1, "手数の上限", "持将棋" };
  } else {
    return false;
  }
  return true;
}

static void afterMove() {
  dropRequest();
  revision++;
  Ending e;
  if (gameEnding(game, e)) finishMatch(e.winner, e.reason, e.result);
}

// ---------- 操作 ----------
// できないときは理由を返す。成功なら nullptr
static const char* matchStart(Kind sente, Kind gote, uint32_t newThinkMs, uint32_t nowMs) {
  if (!childConnected && (sente == KIND_ESP32 || gote == KIND_ESP32)) return "ESP32 が接続されていません";
  if ((phase == PHASE_PLAY || phase == PHASE_PAUSED) && game.count > 0) saveKifu("中断", -1, "中断");
  startMs = nowMs;
  kinds[0] = sente;
  kinds[1] = gote;
  thinkMs = newThinkMs;
  gameInit(game);
  memset(lastReply, 0, sizeof(lastReply));
  message[0] = '\0';
  phase = PHASE_PLAY;
  revision++;
  dropRequest();
  return nullptr;
}

static const char* matchPause(bool on) {
  if (phase != PHASE_PLAY && phase != PHASE_PAUSED) return "対局中ではありません";
  if (on) {
    if (phase == PHASE_PLAY) pauseMatch("一時停止中");
    return nullptr;
  }
  if (childMissing()) return "ESP32 が接続されていません";
  message[0] = '\0';
  phase = PHASE_PLAY;
  return nullptr;
}

static const char* matchResign() {
  if (phase != PHASE_PLAY || turnKind() != KIND_HUMAN) return "投了は、人の手番のときだけできます";
  finishMatch(game.pos.side ^ 1, "投了", "投了");
  return nullptr;
}

static const char* matchHumanMove(Move m) {
  if (phase != PHASE_PLAY || turnKind() != KIND_HUMAN) return "人の手番ではありません";
  if (!playMove(game, m)) return "その手は指せません";
  afterMove();
  return nullptr;
}

// 1つ前の人の手番に戻す
static const char* matchUndo() {
  if (phase != PHASE_PLAY && phase != PHASE_PAUSED) return "対局中ではありません";
  int count = game.count - 1;
  while (count >= 0 && kinds[count & 1] != KIND_HUMAN) count--;
  if (count < 0) return "戻せる手がありません";
  static Move moves[MAX_MOVES];
  memcpy(moves, game.moves, count * sizeof(Move));
  gameLoad(game, moves, count);
  memset(lastReply, 0, sizeof(lastReply));
  revision++;
  dropRequest();
  return nullptr;
}

// ---------- 思考の依頼と返事 ----------
static void retryOrPause(const char* reason) {
  if (retried) {
    pauseMatch(reason);
    return;
  }
  dropRequest();
  retried = true;
}

static void matchReply(Kind kind, const Reply& reply) {
  if (phase != PHASE_PLAY || !requested || reply.seq != seq || kind != turnKind()) return;
  const int side = game.pos.side;
  if (!playMove(game, reply.move)) {
    retryOrPause(kind == KIND_S3 ? "ESP32-S3 から不正な手が2回続けて届いたので止めました" : "ESP32 から不正な手が2回続けて届いたので止めました");
    return;
  }
  lastReply[side] = reply;
  afterMove();
}

// 届いた返事を渡し終えてから呼ぶ
static void matchPoll(uint32_t nowMs) {
  if (phase != PHASE_PLAY) return;
  if (childMissing()) {
    pauseMatch("ESP32 との通信が切れたので止めました。接続が戻ったら再開できます");
    return;
  }
  const Kind kind = turnKind();
  if (kind == KIND_HUMAN) return;
  if (requested && nowMs - requestMs >= thinkMs + REPLY_MARGIN_MS) {
    retryOrPause(kind == KIND_S3 ? "ESP32-S3 から時間内に手が返らないので止めました" : "ESP32 から時間内に手が返らないので止めました");
  }
  if (requested || phase != PHASE_PLAY) return;

  static Job job;
  job.seq = seq;
  job.thinkMs = thinkMs;
  job.count = game.count;
  memcpy(job.moves, game.moves, game.count * sizeof(Move));
  requested = true;
  requestMs = nowMs;
  sendJob(kind, job);
}

// ---------- 画面に渡す状態 ----------
static char stateText[8192];  // 最大でも、指し手 400 と合法手 593 の約 6KB と、その他の約 0.5KB
static size_t stateLength;

static void stateAdd(const char* format, ...) {
  va_list args;
  va_start(args, format);
  const int n = vsnprintf(stateText + stateLength, sizeof(stateText) - stateLength, format, args);
  va_end(args);
  if (n > 0 && stateLength + n < sizeof(stateText)) stateLength += n;
}

static void stateAddMoves(const char* name, const Move* moves, int count) {
  stateAdd(",\"%s\":[", name);
  for (int i = 0; i < count; i++) stateAdd(i ? ",%u" : "%u", moves[i]);
  stateAdd("]");
}

// message と saveError には、JSON で特別な意味になる文字を使わない
static const char* matchState() {
  static const char* const PHASES[] = { "ready", "play", "paused", "over" };
  static Move legal[MAX_LEGAL];
  stateLength = 0;
  stateAdd("{\"rev\":%u,\"phase\":\"%s\",\"message\":\"%s\",\"kinds\":[%d,%d],\"think\":%u,\"child\":%s,\"side\":%d,\"check\":%s", (unsigned)revision,
           PHASES[phase], message, kinds[0], kinds[1], (unsigned)thinkMs, childConnected ? "true" : "false", game.pos.side,
           game.check[game.count] ? "true" : "false");
  stateAdd(",\"info\":[");
  for (int i = 0; i < 2; i++) {
    const Reply& r = lastReply[i];
    stateAdd("%s{\"depth\":%d,\"nodes\":%u,\"score\":%d}", i ? "," : "", r.depth, (unsigned)r.nodes, r.score);
  }
  stateAdd("]");
  stateAdd(",\"saves\":%u,\"saveError\":\"%s\"", (unsigned)saves, saveError);
  stateAddMoves("moves", game.moves, game.count);
  stateAddMoves("legal", legal, phase == PHASE_PLAY && turnKind() == KIND_HUMAN ? legalMoves(game, legal) : 0);
  stateAdd("}");
  return stateText;
}

#endif  // MATCH_H
