// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef AI_H
#define AI_H

// 次の手の思考（親と子で共通）。Arduino の機能に依存しない
//
// 反復深化の主変化探索（PVS）と、駒の取り合いが落ち着くまで読む静止探索。見込みの低い手は、浅く読むか省く。
// 評価は駒と位置の点の合計で、点は EvalTable.h にある。使うメモリは、PSRAM の無い子に合わせて両方のチップで同じにする

#include "Shogi.h"

const int MATE = 30000;                 // 詰みの評価。手数の分だけ小さくなる
const int SCORE_LIMIT = 32000;
const size_t TABLE_ENTRIES = 8192;      // 置換表（2のべき乗）。96KB。ESP32 で連続して取れるのは約 110KB まで
const int MOVE_STACK = 4096;            // 読んでいる途中の全部の深さの、手の一覧（16KB）
const int QUIET_DEPTH = 8;              // 静止探索の深さ
const int QUIET_EVASIONS = 4;           // 静止探索で、王手への応手を全部読む深さ
const int QUIET_MARGIN = 200;           // 静止探索で、駒を取ってもこれ以上足りない手は読まない
const int CHECK_DANGER = 60;            // 相手の玉の安全がこれだけ悪ければ、静止探索の1手目で王手も読む
const int WIN_MARGIN = 180;             // 深さ1つにつきこれだけ上回っていれば、読まずに打ち切る
const int LOSE_MARGIN = 150;            // 深さ1つにつきこれだけ下回っていれば、静かな手は読まない
const int EVAL_LIMIT = 20000;           // 詰みの評価と混ざらないようにする上限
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
const int16_t KILLER_ORDER = 19000;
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

static bool isMate(int score) {
  return score > MATE - 100 || score < 100 - MATE;
}

// 手番の側から見た評価。玉の安全は、相手の持ち駒が多いほど重く見る
static int evaluate(const Position& p) {
  const int safety = p.safety[0] * (1024 + SAFETY_SCALE * p.handWeight[1]) - p.safety[1] * (1024 + SAFETY_SCALE * p.handWeight[0]);
  int score = p.score + safety / 1024;
  if (score > EVAL_LIMIT) score = EVAL_LIMIT;
  if (score < -EVAL_LIMIT) score = -EVAL_LIMIT;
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

// 取り返されて損になる手（最初の取り返しだけを見る）
static bool losing(const Position& p, Move m) {
  return !(m & MOVE_DROP) && PIECE_VALUE[p.sq[moveFrom(m)] & 15] > gain(p, m) && attacked(p, moveTo(m), p.side ^ 1);
}

static int16_t& historyOf(const Position& p, Move m) {
  const uint8_t piece = m & MOVE_DROP ? moveFrom(m) | p.side << 4 : p.sq[moveFrom(m)];
  return historyScore[piece][moveTo(m) - SQUARE_BASE];
}

// 大きくなるほど増えにくくして、±8192 に収める
static void addHistory(int16_t& history, int bonus) {
  history += bonus - history * (bonus < 0 ? -bonus : bonus) / 8192;
}

// skip のほかの手を list に並べ、読む順の点を付けて、終わりの位置を返す。checks なら、駒を取る手、成る手と王手だけ
static MoveItem* listMoves(const Game& g, GenMode mode, MoveItem* list, Move skip, int ply, bool checks = false) {
  const Position& p = g.pos;
  const int checker = g.check[g.count];
  forEachMove(p, mode, [&](Move m) {
    if (m == skip || (checker && !mayEvade(p, m, checker))) return false;
    const int value = gain(p, m);
    if (checks && value == 0 && !mayCheck(p, m)) return false;
    list->move = m;
    if (value > 0) {
      list->order = 20000 + value - PIECE_VALUE[p.sq[moveFrom(m)] & 15] / 8;  // 高い駒を、安い駒で取る手から
    } else {
      list->order = m == killers[ply][0] || m == killers[ply][1] ? KILLER_ORDER : historyOf(p, m);
    }
    list++;
    return false;
  });
  return list;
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
  const bool checks = !check && quietPly == 0 && g.pos.safety[g.pos.side ^ 1] <= -CHECK_DANGER;
  MoveItem* end = listMoves(g, check || checks ? GEN_SEARCH : GEN_NOISY, list, 0, ply, checks);
  for (; list < end; list++) {
    const Move m = pickMove(list, end);
    if (!check) {
      const bool far = base + gain(g.pos, m) + QUIET_MARGIN <= alpha;  // 取っても届かない
      if ((far && !(checks && mayCheck(g.pos, m))) || losing(g.pos, m)) continue;
    }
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

// 置換表の手を指しても、盤が壊れないか。ロックが偶然一致した、別の局面の手かもしれない
static bool playable(const Position& p, Move m) {
  const uint8_t target = p.sq[moveTo(m)];
  if (m & MOVE_DROP) return target == EMPTY && p.hand[p.side][moveFrom(m)] > 0;
  const uint8_t piece = p.sq[moveFrom(m)];
  return piece != EMPTY && piece >> 4 == p.side && (target == EMPTY || (target >> 4 != p.side && (target & 15) != OU));
}

static int search(Game& g, int depth, int alpha, int beta, int ply, MoveItem* list, bool canPass = true);

// 1回パスしても beta 以上なら、その値を返す。届かなければ -SCORE_LIMIT
static int searchPass(Game& g, int depth, int beta, int ply, MoveItem* list) {
  Position& p = g.pos;
  const uint64_t key = p.key;
  p.key += p.side == 0 ? sideKey : -sideKey;
  p.side ^= 1;
  g.moves[g.count++] = 0;
  g.keys[g.count] = p.key;
  g.check[g.count] = 0;
  const int score = -search(g, depth - 3 - depth / 4, -beta, 1 - beta, ply + 1, list, false);
  g.count--;
  p.side ^= 1;
  p.key = key;
  return stopped || score < beta ? -SCORE_LIMIT : isMate(score) ? beta : score;  // パスした後の詰みは、本当の詰みではない
}

static int search(Game& g, int depth, int alpha, int beta, int ply, MoveItem* list, bool canPass) {
  // 4回目の同一局面は対局の結果、それより前の繰り返しは引き分けとみなす
  if (repetition(g, 1) != REP_NONE) {
    const Repetition result = repetition(g, 3);
    return result == REP_WIN ? MATE - ply : result == REP_LOSE ? ply - MATE : 0;
  }
  const bool check = g.check[g.count];
  if (check && depth <= 1) depth++;  // 読みの終わり際の王手は、その応手まで読む
  if (depth <= 0 || outOfRoom(ply, list)) return quiet(g, alpha, beta, ply, 0, list);
  countNode();
  if (stopped) return 0;

  // 詰みの評価は、置換表の中ではその局面からの手数で表す
  TableEntry& entry = table[g.pos.key & (TABLE_ENTRIES - 1)];
  const uint32_t lock = g.pos.key >> 32;
  Move first = 0;
  if (entry.bound != BOUND_NONE && entry.lock == lock) {
    if (playable(g.pos, entry.move)) first = entry.move;
    const int score = entry.score > MATE - 100 ? entry.score - ply : entry.score < 100 - MATE ? entry.score + ply : entry.score;
    if (entry.depth >= depth && (entry.bound == BOUND_EXACT || (entry.bound == BOUND_LOWER ? score >= beta : score <= alpha))) {
      return score;
    }
  }

  // 最善の手順でない局面は、大差なら打ち切る。王手中と、詰みの点を調べているときは省かない
  const bool canPrune = beta - alpha == 1 && !check && !isMate(alpha) && !isMate(beta);
  int eval = 0;
  if (canPrune) {
    eval = evaluate(g.pos);
    if (depth <= 3 && eval - WIN_MARGIN * depth >= beta) return eval;
    if (canPass && depth >= 2 && eval >= beta) {
      const int score = searchPass(g, depth, beta, ply, list);
      if (stopped) return 0;
      if (score >= beta) return score;
    }
  }
  const bool hopeless = canPrune && depth <= 2 && eval + LOSE_MARGIN * depth <= alpha;

  const int alphaStart = alpha;
  int best = -MATE + ply;
  Move bestMove = first;
  int count = 0;
  bool skipped = false;
  MoveItem* const start = list;
  // 置換表の手があれば、ほかの手を並べる前に読む
  bool listed = first == 0;
  *list = { first, 0 };
  MoveItem* end = listed ? listMoves(g, GEN_SEARCH, list, 0, ply) : list + 1;
  for (;; list++) {
    if (list == end && !listed) {
      listed = true;
      end = listMoves(g, GEN_SEARCH, list, first, ply);
    }
    if (list == end) break;
    const Move m = skipped ? list->move : pickMove(list, end);  // 省き始めたら、残りは順番を問わない
    const bool calm = gain(g.pos, m) == 0;
    if (hopeless && calm && count > 0 && !isMate(best) && !mayCheck(g.pos, m)) {
      skipped = true;
      continue;
    }
    Undo u;
    if (!tryMove(g, m, u)) continue;
    count++;

    // 後ろの方の静かな手は浅く読み、alpha を超えたときだけ元の深さで読み直す
    int reduce = 0;
    if (depth >= 3 && count > 4 && calm && !check && !g.check[g.count]) {
      reduce = list->order == KILLER_ORDER ? 1 : 1 + (depth >= 5) + (count > 24) + (count > 72 && depth >= 4);
      if (reduce > depth - 1) reduce = depth - 1;
    }
    int score = 0;
    if (count > 1) {
      score = -search(g, depth - 1 - reduce, -alpha - 1, -alpha, ply + 1, end);
      if (reduce > 0 && !stopped && score > alpha) score = -search(g, depth - 1, -alpha - 1, -alpha, ply + 1, end);
    }
    if (count == 1 || (!stopped && score > alpha && score < beta)) score = -search(g, depth - 1, -beta, -alpha, ply + 1, end);
    takeBack(g, u);
    if (stopped) return 0;
    if (score > best) {
      best = score;
      bestMove = m;
    }
    if (score > alpha) alpha = score;
    if (alpha >= beta) {
      if (calm) {
        const int bonus = depth * depth * 8;
        addHistory(historyOf(g.pos, m), bonus);
        for (const MoveItem* i = start; i < list; i++) {
          if (gain(g.pos, i->move) == 0) addHistory(historyOf(g.pos, i->move), -bonus);
        }
        if (killers[ply][0] != m) {
          killers[ply][1] = killers[ply][0];
          killers[ply][0] = m;
        }
      }
      break;
    }
  }
  if (skipped && best < alphaStart) best = alphaStart;  // 省いた手の評価は、alpha 以下としか分からない

  const int stored = best > MATE - 100 ? best + ply : best < 100 - MATE ? best - ply : best;
  entry = { lock, bestMove, (int16_t)stored, (int8_t)depth, best >= beta ? BOUND_LOWER : best > alphaStart ? BOUND_EXACT : BOUND_UPPER };
  return best;
}

// going が false を返すまで考える。途中で止まった深さも、前の深さの最善手を読み直した後なら、それより良い手を使う
static Reply think(const Job& job, bool (*going)()) {
  Reply reply = {};
  reply.seq = job.seq;
  Game& g = searchGame;
  const bool loaded = job.count < MAX_MOVES && gameLoad(g, job.moves, job.count);

  // 前に考えた局面の続きなら、置換表とヒストリーを引き継ぐ。待ったや新しい対局では消す
  static int lastCount = 0;
  static uint64_t lastKey = 0;
  const bool continued = loaded && lastCount > 0 && job.count > lastCount && g.keys[lastCount] == lastKey;
  lastCount = loaded ? job.count : 0;
  lastKey = g.pos.key;
  if (!loaded) return reply;
  if (!continued) memset(table, 0, TABLE_ENTRIES * sizeof(TableEntry));
  for (auto& row : historyScore) {
    for (int16_t& history : row) history = continued ? history / 4 : 0;
  }
  memset(killers, 0, sizeof(killers));
  keepGoing = going;
  stopped = false;
  nodes = 0;

  int count = 0;
  MoveItem* const list = moveStack;
  MoveItem* const all = listMoves(g, GEN_SEARCH, list, 0, 0);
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
    int best = -SCORE_LIMIT, bestIndex = 0;
    for (int i = 0; i < count; i++) {
      const int noise = list[i].order, alpha = best - noise;
      Undo u;
      tryMove(g, list[i].move, u);
      int score = 0;
      if (i > 0) {
        const int reduce = depth >= 3 && i > 8 && !g.check[g.count] && !g.check[g.count - 1] && !u.captured;
        score = -search(g, depth - 1 - reduce, -alpha - 1, -alpha, 1, list + count);
        if (reduce && !stopped && score > alpha) score = -search(g, depth - 1, -alpha - 1, -alpha, 1, list + count);
      }
      if (i == 0 || (!stopped && score > alpha)) score = -search(g, depth - 1, -SCORE_LIMIT, i == 0 ? SCORE_LIMIT : -alpha, 1, list + count);
      takeBack(g, u);
      if (stopped) break;
      if (score + noise > best) {
        best = score + noise;
        bestIndex = i;
        reply.move = list[i].move;
        reply.score = score;
      }
    }
    if (stopped) break;
    const MoveItem picked = list[bestIndex];
    memmove(list + 1, list, bestIndex * sizeof(MoveItem));  // 次の深さは、この手から読む
    list[0] = picked;
    reply.depth = depth;
    if (count == 1 || isMate(reply.score)) break;
  }
  reply.nodes = nodes;
  return reply;
}

#endif  // AI_H
