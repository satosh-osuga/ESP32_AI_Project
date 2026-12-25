// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef AI_H
#define AI_H

// 次の手の思考（親と子で共通）。Arduino の機能に依存しない
//
// 最初の手の候補ごとに、その後を簡単な方策で PLAYOUT_DEPTH まで進める試行（プレイアウト）を繰り返し、平均の評価が良い手を選ぶ。
// 有望な候補ほど多く試す（UCB）。おばけ側は、3匹の手の組み合わせを1つの候補とする

#include <math.h>
#include "Game.h"

const int PLAYOUT_DEPTH = 24;     // 試行で先読みするティック数
const float UCB_WEIGHT = 12;       // 大きいほど、候補をまんべんなく試す（単位はエサの数）
const int VALUE_DOT = 64;         // 評価の単位。エサ1個分（早く食べるほど高く、1個あたり 64〜41）
const int VALUE_REPEL = 6 * VALUE_DOT;
const int VALUE_GUIDE = 6 * VALUE_DOT;  // ランナーの最初の手が、最も近いエサに近づくとき。遠回りとの差は試行の運に埋もれるので補う
const int VALUE_END = 80 * VALUE_DOT;  // 捕まる（マイナス）、食べ切る

enum Side : uint8_t { SIDE_RUNNER, SIDE_GHOSTS };

struct Job {
  uint32_t seq;
  uint32_t side;
  Board board;
};

struct Reply {
  uint32_t seq;
  uint32_t playouts;
  uint8_t move[ACTORS];  // 担当する側の分だけを使う
};

static uint32_t randomState = 2463534242;  // 思考タスクだけが使う

static uint32_t random32() {
  randomState ^= randomState << 13;
  randomState ^= randomState >> 17;
  return randomState ^= randomState << 5;
}

static uint8_t dotDist[CELLS];  // 思考を始めた時点の盤面で、最も近いエサまでの距離

static void dotDistInit(const Board& b) {
  static uint16_t queue[CELLS];
  int head = 0, tail = 0;
  memset(dotDist, 0xFF, sizeof(dotDist));
  for (int i = 0; i < CELLS; i++) {
    if (!hasDot(b, i)) continue;
    dotDist[i] = 0;
    queue[tail++] = i;
  }
  while (head < tail) {
    const int c = queue[head++];
    for (int to : nextCell[c]) {
      if (to < 0 || dotDist[to] != 0xFF) continue;
      dotDist[to] = dotDist[c] + 1;
      queue[tail++] = to;
    }
  }
}

// ランナーの方策：近くのおばけを避け、エサの方へ進む
static int runnerPolicy(const Board& b, uint32_t random) {
  const int pos = b.pos[0];
  int best = DIR_STAY, bestScore = -10000;
  for (int d = 0; d < DIR_COUNT; d++) {
    const int to = nextCell[pos][d];
    if (to < 0) continue;
    int score = random >> d * 3 & 7;
    if (hasDot(b, to)) score += 12;
    if (dotDist[to] < dotDist[pos]) score += 6;
    if (d == opposite(b.dir[0])) score -= 6;
    for (int g = 1; g < ACTORS; g++) {
      const int gap = dist[b.pos[g]][to];
      if (gap > 5 || b.wait[g] > gap) continue;
      if (b.fright[g] > gap) {
        score += 12 - 2 * gap;
      } else {
        score -= gap <= 1 ? 200 : 40 - 6 * gap;
      }
    }
    if (score > bestScore) {
      bestScore = score;
      best = d;
    }
  }
  return best;
}

// おばけの方策：ランナーを追い、弱っている間は離れる。3匹が同じ道に並ばないように、ときどき違う道を選ぶ
static int ghostPolicy(const Board& b, int ghost, uint32_t random) {
  const int pos = b.pos[ghost];
  const int away = b.fright[ghost] > 0 ? 1 : -1;
  const bool wander = (random >> 12 & 3) == 0;
  int best = DIR_STAY, bestScore = -10000;
  for (int d = 0; d < DIR_COUNT; d++) {
    const int to = nextCell[pos][d];
    if (to < 0) continue;
    int score = random >> d * 3 & 7;
    if (d == opposite(b.dir[ghost])) score -= 6;
    if (!wander) score += away * 6 * dist[b.pos[0]][to];
    if (score > bestScore) {
      bestScore = score;
      best = d;
    }
  }
  return best;
}

// 1回の試行。ランナーから見た評価を返す
static int playout(const Job& job, const uint8_t first[ACTORS]) {
  Board b = job.board;
  int value = 0;
  for (int t = 0; t < PLAYOUT_DEPTH; t++) {
    uint8_t move[ACTORS];
    move[0] = runnerPolicy(b, random32());
    for (int g = 1; g < ACTORS; g++) move[g] = canMove(b, g) ? ghostPolicy(b, g, random32()) : DIR_STAY;
    if (t == 0) {
      if (job.side == SIDE_RUNNER) {
        move[0] = first[0];
        if (dotDist[nextCell[b.pos[0]][first[0]]] < dotDist[b.pos[0]]) value += VALUE_GUIDE;
      } else {
        memcpy(move + 1, first + 1, GHOSTS);
      }
    }
    const int events = step(b, move);
    if (events & EVENT_DOT) value += VALUE_DOT - t;
    if (events & EVENT_REPEL) value += VALUE_REPEL;
    if (events & EVENT_CLEAR) return value + VALUE_END;
    if (events & EVENT_CAUGHT) return value - VALUE_END - (PLAYOUT_DEPTH - t) * VALUE_DOT / 2;
    if (events & EVENT_TIME) return value;
  }

  // 先読みの中に差が出ないときの手がかり：ランナーは残りのエサに近いほど、おばけはランナーに近いほど良い
  const uint8_t* fromRunner = dist[b.pos[0]];
  int nearest = 0xFF;
  for (int w = 0; w < DOT_WORDS; w++) {
    for (uint32_t bits = b.dots[w]; bits; bits &= bits - 1) {
      const int d = fromRunner[w * 32 + __builtin_ctz(bits)];
      if (d < nearest) nearest = d;
    }
  }
  value -= nearest * VALUE_DOT / 4;
  for (int g = 1; g < ACTORS; g++) value += fromRunner[b.pos[g]] * VALUE_DOT / 16;
  return value;
}

struct Candidate {
  uint8_t move[ACTORS];
  float total;
  uint32_t count;
};

static int listCandidates(const Job& job, Candidate* list) {
  int count = 1;
  memset(list[0].move, DIR_STAY, ACTORS);
  const int begin = job.side == SIDE_RUNNER ? 0 : 1;
  const int end = job.side == SIDE_RUNNER ? 1 : ACTORS;
  for (int a = begin; a < end; a++) {
    // 今の候補のそれぞれに、このおばけが進める方向を掛け合わせる。動けないときは、進める方向のどれか1つにする
    const int base = count;
    int dirs = 0;
    for (int d = 0; d < DIR_COUNT; d++) {
      if (nextCell[job.board.pos[a]][d] < 0 || (dirs > 0 && !canMove(job.board, a))) continue;
      for (int i = 0; i < base; i++) {
        Candidate& c = list[dirs * base + i];
        c = list[i];
        c.move[a] = d;
      }
      dirs++;
    }
    count = base * dirs;
  }
  for (int i = 0; i < count; i++) {
    list[i].total = 0;
    list[i].count = 0;
  }
  return count;
}

// keepGoing（引数は、済んだ試行の回数）が false を返すまで考える
static Reply think(const Job& job, bool (*keepGoing)(uint32_t playouts)) {
  static Candidate list[64];  // 4方向の、おばけ3匹分の組み合わせ
  const int count = listCandidates(job, list);
  const float sign = job.side == SIDE_RUNNER ? 1 : -1;
  dotDistInit(job.board);

  // どの候補も、n 回目の試行には同じ乱数を使う。運の差が消えて、手の差が少ない回数で見える
  const uint32_t seed = random32();

  Reply reply = {};
  reply.seq = job.seq;
  do {
    int pick = reply.playouts;
    if (pick >= count) {
      const float logTotal = logf(reply.playouts);
      float best = -INFINITY;
      for (int i = 0; i < count; i++) {
        const float n = list[i].count;
        const float score = list[i].total / n + UCB_WEIGHT * VALUE_DOT * sqrtf(logTotal / n);
        if (score > best) {
          best = score;
          pick = i;
        }
      }
    }
    randomState = (seed ^ list[pick].count * 2654435761U) | 1;  // 0 になると、乱数が止まる
    list[pick].total += sign * playout(job, list[pick].move);
    list[pick].count++;
    reply.playouts++;
  } while (keepGoing(reply.playouts));

  const Candidate* best = list;
  for (int i = 1; i < count; i++) {
    if (list[i].count > best->count) best = &list[i];
  }
  memcpy(reply.move, best->move, ACTORS);
  return reply;
}

#endif  // AI_H
