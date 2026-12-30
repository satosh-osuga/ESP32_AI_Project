// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef AI_H
#define AI_H

// 次の手の思考（親と子で共通）。Arduino の機能に依存しない
//
// 反復深化のアルファベータ探索と、駒の取り合いが落ち着くまで読む静止探索。最後まで読み終えた深さの手を返す。
// 使うメモリは、PSRAM の無い子に合わせて両方のチップで同じにする

#include "Shogi.h"

const int MATE = 30000;                 // 詰みの評価。手数の分だけ小さくなる
const int SCORE_LIMIT = 32000;
const size_t TABLE_ENTRIES = 8192;      // 置換表（2のべき乗）。96KB。ESP32 で連続して取れるのは約 110KB まで
const int MOVE_STACK = 4096;            // 読んでいる途中の全部の深さの、手の一覧（16KB）
const int QUIET_DEPTH = 8;              // 静止探索の深さ
const int QUIET_EVASIONS = 4;           // 静止探索で、王手への応手を全部読む深さ
const int OPENING_MOVES = 20;           // この手数までは、評価の近い手から乱数で選ぶ
const int OPENING_NOISE = 25;           // そのときに加える乱数の幅（歩が 100）

struct Job {
  uint32_t seq;
  uint32_t thinkMs;
  uint16_t count;
  Move moves[MAX_MOVES];                // 初期局面からの指し手
};

struct Reply {
  uint32_t seq;
  uint32_t nodes;                       // 調べた局面の数
  int16_t score;                        // 指す側から見た評価
  Move move;                            // 指せないとき（局面を再現できない）は 0
  uint8_t depth;                        // 読み終えた深さ
};

enum Bound : uint8_t { BOUND_NONE, BOUND_EXACT, BOUND_LOWER, BOUND_UPPER };

struct TableEntry {
  uint32_t lock;
  Move move;
  int16_t score;
  int8_t depth;
  uint8_t bound;
};

struct MoveItem {
  Move move;
  int16_t order;
};

// 以下は思考タスクだけが使う
static TableEntry* table = nullptr;     // thinkBegin で確保する
static Game searchGame;
static MoveItem moveStack[MOVE_STACK];
static int16_t historyScore[32][SQUARE_RANGE];
static Move killers[MAX_PLY][2];
static uint32_t randomState = 2463534242;
static uint32_t nodes;
static bool stopped;
static bool (*keepGoing)();

static uint32_t random32() {
  randomState ^= randomState << 13;
  randomState ^= randomState >> 17;
  return randomState ^= randomState << 5;
}

static void countNode() {
  if ((++nodes & 127) == 0 && !keepGoing()) stopped = true;
}

// 手番の側から見た評価：駒と位置の合計に、玉のまわりの守りと攻めの駒を加える
static int evaluate(const Position& p) {
  static const int8_t GUARD[9] = { 0, 14, 8, 0, 0, 0, 0, 0, 0 };
  static const int8_t THREAT[9] = { 0, 45, 30, 12, 0, 0, 0, 0, 0 };
  const int kingRow[2] = { rowOf(p.king[0]), rowOf(p.king[1]) };
  const int kingCol[2] = { colOf(p.king[0]), colOf(p.king[1]) };
  int score = p.score;
  for (int row = 0; row < 9; row++) {
    const uint8_t* line = &p.sq[squareOf(row, 0)];
    for (int col = 0; col < 9; col++) {
      const int type = line[col] & 15;
      if (type < GI || type == KA || type == HI || type == OU) continue;
      const int side = line[col] >> 4;
      int distance[2];
      for (int k = 0; k < 2; k++) {
        const int dy = row > kingRow[k] ? row - kingRow[k] : kingRow[k] - row;
        const int dx = col > kingCol[k] ? col - kingCol[k] : kingCol[k] - col;
        distance[k] = dy > dx ? dy : dx;
      }
      const int value = GUARD[distance[side]] + THREAT[distance[side ^ 1]];
      score += side == 0 ? value : -value;
    }
  }
  return p.side == 0 ? score : -score;
}

// 取る駒の価値と、成って増える価値
static int gain(const Position& p, Move m) {
  if (m & MOVE_DROP) return 0;
  const int captured = p.sq[moveTo(m)] & 15;
  int value = captured ? PIECE_VALUE[captured] + HAND_VALUE[captured & 7] : 0;
  if (m & MOVE_PROMOTE) {
    const int type = p.sq[moveFrom(m)] & 15;
    value += PIECE_VALUE[type | PROMOTED] - PIECE_VALUE[type];
  }
  return value;
}

// 手を list に並べ、読む順の点を付けて、終わりの位置を返す
static MoveItem* listMoves(const Position& p, GenMode mode, MoveItem* list, Move first, int ply) {
  MoveItem* end = list;
  forEachMove(p, mode, [&](Move m) {
    const uint8_t piece = m & MOVE_DROP ? moveFrom(m) | p.side << 4 : p.sq[moveFrom(m)];
    const int value = gain(p, m);
    int order;
    if (m == first) {
      order = 32000;
    } else if (value > 0) {
      order = 20000 + value - PIECE_VALUE[piece & 15] / 8;  // 高い駒を、安い駒で取る手から
    } else if (m == killers[ply][0] || m == killers[ply][1]) {
      order = 19000;
    } else {
      order = historyScore[piece][moveTo(m) - SQUARE_BASE];
    }
    end->move = m;
    end->order = order;
    end++;
    return false;
  });
  return end;
}

// 残りの中で最も点の高い手を先頭に持ってくる
static Move pickMove(MoveItem* list, const MoveItem* end) {
  MoveItem* best = list;
  for (MoveItem* i = list + 1; i < end; i++) {
    if (i->order > best->order) best = i;
  }
  const MoveItem picked = *best;
  *best = *list;
  *list = picked;
  return picked.move;
}

static bool outOfRoom(int ply, const MoveItem* list) {
  return ply >= MAX_PLY - 1 || list + MAX_LEGAL > moveStack + MOVE_STACK;
}

static int quiet(Game& g, int alpha, int beta, int ply, int quietPly, MoveItem* list) {
  countNode();
  if (stopped) return 0;
  const bool check = g.check[g.count] && quietPly < QUIET_EVASIONS;
  int best = -MATE + ply;  // 王手で合法手が無ければ、このまま返す
  if (!check || outOfRoom(ply, list)) {
    best = evaluate(g.pos);
    if (best >= beta || quietPly >= QUIET_DEPTH || outOfRoom(ply, list)) return best;
    if (best > alpha) alpha = best;
  }
  const int base = best;
  MoveItem* end = listMoves(g.pos, check ? GEN_SEARCH : GEN_NOISY, list, 0, ply);
  for (; list < end; list++) {
    const Move m = pickMove(list, end);
    if (!check && base + gain(g.pos, m) + 200 <= alpha) continue;  // 取っても届かない
    Undo u;
    if (!tryMove(g, m, u)) continue;
    const int score = -quiet(g, -beta, -alpha, ply + 1, quietPly + 1, end);
    takeBack(g, u);
    if (stopped) return 0;
    if (score > best) best = score;
    if (score > alpha) alpha = score;
    if (alpha >= beta) break;
  }
  return best;
}

static int search(Game& g, int depth, int alpha, int beta, int ply, MoveItem* list) {
  // 4回目の同一局面は対局の結果、それより前の繰り返しは引き分けとみなす
  if (repetition(g, 1) != REP_NONE) {
    const Repetition result = repetition(g, 3);
    return result == REP_WIN ? MATE - ply : result == REP_LOSE ? ply - MATE : 0;
  }
  if (depth <= 0 || outOfRoom(ply, list)) return quiet(g, alpha, beta, ply, 0, list);
  countNode();
  if (stopped) return 0;

  // 詰みの評価は、置換表の中ではその局面からの手数で表す
  TableEntry& entry = table[g.pos.key & (TABLE_ENTRIES - 1)];
  const uint32_t lock = g.pos.key >> 32;
  Move first = 0;
  if (entry.bound != BOUND_NONE && entry.lock == lock) {
    first = entry.move;
    const int score = entry.score > MATE - 100 ? entry.score - ply : entry.score < 100 - MATE ? entry.score + ply : entry.score;
    if (entry.depth >= depth && (entry.bound == BOUND_EXACT || (entry.bound == BOUND_LOWER ? score >= beta : score <= alpha))) {
      return score;
    }
  }

  const int alphaStart = alpha;
  int best = -MATE + ply;
  Move bestMove = 0;
  MoveItem* end = listMoves(g.pos, GEN_SEARCH, list, first, ply);
  for (; list < end; list++) {
    const Move m = pickMove(list, end);
    Undo u;
    if (!tryMove(g, m, u)) continue;
    const int score = -search(g, depth - 1, -beta, -alpha, ply + 1, end);
    takeBack(g, u);
    if (stopped) return 0;
    if (score > best) {
      best = score;
      bestMove = m;
    }
    if (score > alpha) alpha = score;
    if (alpha >= beta) {
      if (gain(g.pos, m) == 0) {
        const uint8_t piece = m & MOVE_DROP ? moveFrom(m) | g.pos.side << 4 : g.pos.sq[moveFrom(m)];
        int16_t& history = historyScore[piece][moveTo(m) - SQUARE_BASE];
        if (history < 15000) history += depth * depth;
        if (killers[ply][0] != m) {
          killers[ply][1] = killers[ply][0];
          killers[ply][0] = m;
        }
      }
      break;
    }
  }

  const int stored = best > MATE - 100 ? best + ply : best < 100 - MATE ? best - ply : best;
  entry = { lock, bestMove, (int16_t)stored, (int8_t)depth, best >= beta ? BOUND_LOWER : best > alphaStart ? BOUND_EXACT : BOUND_UPPER };
  return best;
}

// going が false を返すまで考える
static Reply think(const Job& job, bool (*going)()) {
  Reply reply = {};
  reply.seq = job.seq;
  Game& g = searchGame;
  if (job.count >= MAX_MOVES || !gameLoad(g, job.moves, job.count)) return reply;

  memset(table, 0, TABLE_ENTRIES * sizeof(TableEntry));
  memset(historyScore, 0, sizeof(historyScore));
  memset(killers, 0, sizeof(killers));
  keepGoing = going;
  stopped = false;
  nodes = 0;

  int count = 0;
  MoveItem* const list = moveStack;
  MoveItem* const all = listMoves(g.pos, GEN_SEARCH, list, 0, 0);
  for (MoveItem* i = list; i < all; i++) {
    const Move m = pickMove(i, all);
    Undo u;
    if (!tryMove(g, m, u)) continue;
    takeBack(g, u);
    list[count].move = m;
    list[count++].order = g.count < OPENING_MOVES ? random32() % OPENING_NOISE : 0;  // ここからは、評価に加える乱数として使う
  }
  if (count == 0) return reply;
  reply.move = list[0].move;

  for (int depth = 1; depth < MAX_PLY; depth++) {
    int best = -SCORE_LIMIT, bestScore = 0, bestIndex = 0;
    for (int i = 0; i < count; i++) {
      const int noise = list[i].order;
      Undo u;
      tryMove(g, list[i].move, u);
      const int score = -search(g, depth - 1, -SCORE_LIMIT, noise - best, 1, list + count);
      takeBack(g, u);
      if (stopped) break;
      if (score + noise > best) {
        best = score + noise;
        bestScore = score;
        bestIndex = i;
      }
    }
    if (stopped) break;
    const MoveItem picked = list[bestIndex];
    memmove(list + 1, list, bestIndex * sizeof(MoveItem));  // 次の深さは、この手から読む
    list[0] = picked;
    reply.move = picked.move;
    reply.score = bestScore;
    reply.depth = depth;
    if (count == 1 || bestScore > MATE - 100 || bestScore < 100 - MATE) break;
  }
  reply.nodes = nodes;
  return reply;
}

#endif  // AI_H
