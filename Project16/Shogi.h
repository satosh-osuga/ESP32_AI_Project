// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SHOGI_H
#define SHOGI_H

// 将棋の局面とルール（親と子で共通）。Arduino の機能に依存しない
//
// マスの番号は (段 + 2) * 10 + 列 + 1。段は 0 が一段目、列は 0 が９筋。左右と上下を壁で囲み、桂馬の動きも配列からはみ出さない

#include <stddef.h>
#include <stdint.h>
#include <string.h>

const int MAX_MOVES = 400;       // この手数で引き分け
const int MAX_PLY = 32;          // 先読みの深さの上限（静止探索を含む）
const int MAX_LEGAL = 593;       // 1つの局面の合法手の最大数

const int SQUARES = 131;
const int SQUARE_BASE = 20;      // 盤上のマスの番号は 21〜109。表の添字は、これを引いて小さくする
const int SQUARE_RANGE = 90;

// 駒：下位4ビットが種類（成ると +8）、+16 が後手
enum Piece : uint8_t { EMPTY, FU, KY, KE, GI, KI, KA, HI, OU, TO, NY, NK, NG, UM = 14, RY };
const uint8_t PROMOTED = 8;
const uint8_t GOTE = 16;
const uint8_t WALL = 16;         // 種類が無いので、どこにも利かない

// 指し手：0-6 移動先、7-13 移動元（打つときは駒の種類）、14 成る、15 打つ。0 は「手なし」
typedef uint16_t Move;
const Move MOVE_PROMOTE = 1 << 14;
const Move MOVE_DROP = 1 << 15;

static inline int moveTo(Move m) { return m & 127; }
static inline int moveFrom(Move m) { return m >> 7 & 127; }
static inline int rowOf(int square) { return square / 10 - 2; }
static inline int colOf(int square) { return square % 10 - 1; }
static inline int squareOf(int row, int col) { return (row + 2) * 10 + col + 1; }

struct Position {
  uint8_t sq[SQUARES];
  uint8_t hand[2][8];            // [先手0/後手1][駒の種類]
  uint8_t king[2];
  uint8_t side;                  // 手番
  int score;                     // 駒と位置の評価の合計（先手から見て）
  uint64_t key;                  // 盤、持ち駒、手番のハッシュ
};

struct Undo {
  uint64_t key;
  int score;
  uint8_t captured;
};

// 対局：指し手と、千日手の判定に使う各局面の記録。先読みの手も後ろに積む
struct Game {
  Position pos;
  int count;                                // 指した手数
  Move moves[MAX_MOVES + MAX_PLY];
  uint64_t keys[MAX_MOVES + MAX_PLY + 1];   // [n] は n 手目の後の局面
  bool check[MAX_MOVES + MAX_PLY + 1];      // その局面で、手番の側が王手をかけられているか
};

// ---------- 表 ----------
// 方向は 0 左上、1 上、2 右上、3 左、4 右、5 左下、6 下、7 右下。反対は 7 - d
static const int8_t DELTA[8] = { -11, -10, -9, -1, 1, 9, 10, 11 };

static const int16_t PIECE_VALUE[16] = { 0, 100, 300, 350, 500, 550, 800, 1000, 0, 550, 530, 540, 550, 0, 1150, 1350 };
static const int16_t HAND_VALUE[8] = { 0, 110, 330, 370, 530, 590, 880, 1100 };

static uint8_t stepMask[32];     // 1マスだけ進める方向
static uint8_t slideMask[32];    // どこまでも進める方向
static int16_t pieceScore[32][SQUARE_RANGE];
static uint64_t pieceKey[32][SQUARE_RANGE];
static uint64_t handKey[2][8];
static uint64_t sideKey;

// 位置の評価（先手から見た段と列）
static int squareBonus(int type, int row, int col) {
  static const int8_t KING_COL[9] = { 25, 30, 20, 5, 0, 0, 10, 30, 25 };
  switch (type) {
    case FU: return (6 - row) * 4 + (row == 5 && col == 2 ? 15 : 0) + (col == 7 ? (6 - row) * 6 : 0);  // 角道と飛車先
    case KE: return row == 8 ? 0 : 5;
    case GI: return (row < 4 ? 4 : 8 - row) * 6 + (col == 0 || col == 8 ? -10 : 0);
    case KI: return row == 7 ? 8 : row < 7 ? (row - 7) * 3 : 0;
    case OU: return row >= 7 ? KING_COL[col] + (row == 8 ? 5 : 0) : (row - 7) * 25;
    default: return 0;
  }
}

static uint64_t nextKey() {
  static uint64_t state = 88172645463325252ULL;
  state ^= state << 13;
  state ^= state >> 7;
  return state ^= state << 17;
}

static void tablesInit() {
  // 種類ごとの方向（先手）。後手は方向を反対にする
  static const uint8_t GOLD = 0x5F, DIAGONAL = 0xA5, STRAIGHT = 0x5A;
  static const uint8_t STEP[16] = { 0, 0x02, 0, 0, 0xA7, GOLD, 0, 0, 0xFF, GOLD, GOLD, GOLD, GOLD, 0, STRAIGHT, DIAGONAL };
  static const uint8_t SLIDE[16] = { 0, 0, 0x02, 0, 0, 0, DIAGONAL, STRAIGHT, 0, 0, 0, 0, 0, 0, DIAGONAL, STRAIGHT };
  for (int t = 0; t < 16; t++) {
    stepMask[t] = STEP[t];
    slideMask[t] = SLIDE[t];
    stepMask[t | GOTE] = slideMask[t | GOTE] = 0;
    for (int d = 0; d < 8; d++) {
      if (STEP[t] >> d & 1) stepMask[t | GOTE] |= 0x80 >> d;
      if (SLIDE[t] >> d & 1) slideMask[t | GOTE] |= 0x80 >> d;
    }
    for (int row = 0; row < 9; row++) {
      for (int col = 0; col < 9; col++) {
        const int s = squareOf(row, col) - SQUARE_BASE;
        pieceScore[t][s] = PIECE_VALUE[t] + squareBonus(t, row, col);
        pieceScore[t | GOTE][s] = -(PIECE_VALUE[t] + squareBonus(t, 8 - row, 8 - col));
        pieceKey[t][s] = nextKey();
        pieceKey[t | GOTE][s] = nextKey();
      }
    }
  }
  for (auto& side : handKey) {
    for (uint64_t& key : side) key = nextKey();
  }
  sideKey = nextKey();
}

// ---------- 局面 ----------
// ハッシュは足し算で合計するので、持ち駒の枚数もそのまま表せる
static inline void putPiece(Position& p, int square, uint8_t piece) {
  p.sq[square] = piece;
  p.key += pieceKey[piece][square - SQUARE_BASE];
  p.score += pieceScore[piece][square - SQUARE_BASE];
}

static inline void removePiece(Position& p, int square) {
  const uint8_t piece = p.sq[square];
  p.sq[square] = EMPTY;
  p.key -= pieceKey[piece][square - SQUARE_BASE];
  p.score -= pieceScore[piece][square - SQUARE_BASE];
}

static inline void addHand(Position& p, int side, int type, int n) {
  p.hand[side][type] += n;
  p.key += n > 0 ? handKey[side][type] : -handKey[side][type];
  p.score += side == 0 ? n * HAND_VALUE[type] : -n * HAND_VALUE[type];
}

static void doMove(Position& p, Move m, Undo& u) {
  const int us = p.side, to = moveTo(m);
  u.key = p.key;
  u.score = p.score;
  u.captured = p.sq[to];
  uint8_t piece;
  if (m & MOVE_DROP) {
    piece = moveFrom(m) | us << 4;
    addHand(p, us, moveFrom(m), -1);
  } else {
    piece = p.sq[moveFrom(m)];
    removePiece(p, moveFrom(m));
    if (u.captured) {
      removePiece(p, to);
      addHand(p, us, u.captured & 7, 1);
    }
    if (m & MOVE_PROMOTE) piece |= PROMOTED;
    if ((piece & 15) == OU) p.king[us] = to;
  }
  putPiece(p, to, piece);
  p.side ^= 1;
  p.key += us == 0 ? sideKey : -sideKey;
}

static void undoMove(Position& p, Move m, const Undo& u) {
  const int us = p.side ^= 1, to = moveTo(m);
  if (m & MOVE_DROP) {
    p.sq[to] = EMPTY;
    p.hand[us][moveFrom(m)]++;
  } else {
    uint8_t piece = p.sq[to];
    if (m & MOVE_PROMOTE) piece &= ~PROMOTED;
    p.sq[moveFrom(m)] = piece;
    p.sq[to] = u.captured;
    if (u.captured) p.hand[us][u.captured & 7]--;
    if ((piece & 15) == OU) p.king[us] = moveFrom(m);
  }
  p.key = u.key;
  p.score = u.score;
}

// by の側の駒が target に利いているか
static bool attacked(const Position& p, int target, int by) {
  for (int d = 0; d < 8; d++) {
    int s = target + DELTA[d];
    uint8_t piece = p.sq[s];
    uint8_t mask = stepMask[piece] | slideMask[piece];
    if (piece == EMPTY) {
      do piece = p.sq[s += DELTA[d]];
      while (piece == EMPTY);
      mask = slideMask[piece];
    }
    if (piece >> 4 == by && mask >> (7 - d) & 1) return true;
  }
  const int back = by == 0 ? 20 : -20;
  const uint8_t knight = KE | by << 4;
  return p.sq[target + back - 1] == knight || p.sq[target + back + 1] == knight;
}

static inline bool inCheck(const Position& p) {
  return attacked(p, p.king[p.side], p.side ^ 1);
}

// ---------- 手の生成 ----------
enum GenMode { GEN_ALL, GEN_SEARCH, GEN_NOISY };  // 全部／歩・角・飛の損な不成を除く／駒を取る手と成る手だけ

// 二歩と行き所のない駒を除いた手を f に渡す。f が true を返したら止めて true を返す。王手放置と打ち歩詰めは tryMove で調べる
template <typename F>
static bool forEachMove(const Position& p, GenMode mode, F f) {
  const int us = p.side;
  bool pawnFile[9] = {};
  for (int row = 0; row < 9; row++) {
    for (int col = 0; col < 9; col++) {
      const int from = squareOf(row, col);
      const uint8_t piece = p.sq[from];
      if (piece == EMPTY || piece >> 4 != us) continue;
      const int type = piece & 15;
      if (type == FU) pawnFile[col] = true;
      const bool canPromote = type < OU && type != KI;
      const bool fromZone = (us == 0 ? row : 8 - row) <= 2;

      // 止めるときに true
      auto emit = [&](int to) {
        const int depth = us == 0 ? rowOf(to) : 8 - rowOf(to);
        const Move m = to | from << 7;
        const bool promote = canPromote && (fromZone || depth <= 2);
        if (promote && f((Move)(m | MOVE_PROMOTE))) return true;
        if (mode == GEN_NOISY && p.sq[to] == EMPTY) return false;
        if (promote) {
          if (depth == 0 && (type == FU || type == KY)) return false;
          if (depth <= 1 && type == KE) return false;
          if (mode != GEN_ALL && (type == FU || type == KA || type == HI)) return false;
        }
        return (bool)f(m);
      };
      auto blocked = [&](uint8_t target) { return target == WALL || (target != EMPTY && target >> 4 == us); };

      if (type == KE) {
        for (int dx = -1; dx <= 1; dx += 2) {
          const int to = from + (us == 0 ? -20 : 20) + dx;
          // 桂馬は2段先なので、壁の外（配列の余り）にも WALL を入れてある
          if (!blocked(p.sq[to]) && emit(to)) return true;
        }
        continue;
      }
      const uint8_t slide = slideMask[piece];
      for (uint32_t dirs = stepMask[piece] | slide; dirs; dirs &= dirs - 1) {
        const int d = __builtin_ctz(dirs);
        for (int to = from + DELTA[d]; !blocked(p.sq[to]); to += DELTA[d]) {
          if (emit(to)) return true;
          if (p.sq[to] != EMPTY || !(slide >> d & 1)) break;
        }
      }
    }
  }
  if (mode == GEN_NOISY) return false;

  for (int type = HI; type >= FU; type--) {
    if (p.hand[us][type] == 0) continue;
    const int deny = type == KE ? 2 : type == FU || type == KY ? 1 : 0;  // 打てない奥の段の数
    for (int depth = deny; depth < 9; depth++) {
      const int row = us == 0 ? depth : 8 - depth;
      for (int col = 0; col < 9; col++) {
        const int to = squareOf(row, col);
        if (p.sq[to] != EMPTY || (type == FU && pawnFile[col])) continue;
        if (f((Move)(to | type << 7 | MOVE_DROP))) return true;
      }
    }
  }
  return false;
}

// 王手放置だけを調べる。打ち歩詰めの判定（歩の王手への応手に、打つ手は無い）と、自己テストに使う
static bool hasLegalMove(Position& p) {
  return forEachMove(p, GEN_SEARCH, [&](Move m) {
    Undo u;
    doMove(p, m, u);
    const bool ok = !attacked(p, p.king[p.side ^ 1], p.side);
    undoMove(p, m, u);
    return ok;
  });
}

// forEachMove の手を指す。反則なら何もせずに false
static bool tryMove(Game& g, Move m, Undo& u) {
  Position& p = g.pos;
  doMove(p, m, u);
  bool legal = !attacked(p, p.king[p.side ^ 1], p.side);
  const bool check = legal && inCheck(p);
  if (check && (m & MOVE_DROP) && moveFrom(m) == FU) legal = hasLegalMove(p);  // 打ち歩詰め
  if (!legal) {
    undoMove(p, m, u);
    return false;
  }
  g.moves[g.count++] = m;
  g.keys[g.count] = p.key;
  g.check[g.count] = check;
  return true;
}

static void takeBack(Game& g, const Undo& u) {
  undoMove(g.pos, g.moves[--g.count], u);
}

// 外から来た手を確かめてから指す。合法手でなければ false
static bool playMove(Game& g, Move move) {
  Undo u;
  return g.count < MAX_MOVES && forEachMove(g.pos, GEN_ALL, [&](Move m) { return m == move; }) && tryMove(g, move, u);
}

// ---------- 対局 ----------
// 盤は SFEN の1つ目の欄の形。正しい文字列だけを渡す
static void gameSetup(Game& g, const char* sfen, int side, int blackPawns, int blackGolds) {
  static const char LETTERS[] = " PLNSGBRK";
  g.count = 0;
  Position& p = g.pos;
  memset(&p, 0, sizeof(p));
  memset(p.sq, WALL, sizeof(p.sq));
  for (int row = 0; row < 9; row++) {
    for (int col = 0; col < 9; col++) p.sq[squareOf(row, col)] = EMPTY;
  }
  int row = 0, col = 0;
  for (; *sfen; sfen++) {
    if (*sfen == '/') {
      row++;
      col = 0;
    } else if (*sfen <= '9') {
      col += *sfen - '0';
    } else {
      const bool gote = *sfen >= 'a';
      const int type = strchr(LETTERS, gote ? *sfen - 32 : *sfen) - LETTERS;
      if (type == OU) p.king[gote] = squareOf(row, col);
      putPiece(p, squareOf(row, col++), type | (gote ? GOTE : 0));
    }
  }
  for (int i = 0; i < blackPawns; i++) addHand(p, 0, FU, 1);
  for (int i = 0; i < blackGolds; i++) addHand(p, 0, KI, 1);
  p.side = side;
  if (side == 1) p.key += sideKey;
  g.keys[0] = p.key;
  g.check[0] = inCheck(p);
}

static void gameInit(Game& g) {
  gameSetup(g, "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL", 0, 0, 0);
}

// 初期局面から指し手の列を再現する
static bool gameLoad(Game& g, const Move* moves, int count) {
  gameInit(g);
  for (int i = 0; i < count; i++) {
    if (!playMove(g, moves[i])) return false;
  }
  return true;
}

enum Repetition { REP_NONE, REP_DRAW, REP_WIN, REP_LOSE };  // 勝ち負けは、手番の側から見て

// 今の局面が、前に times 回以上現れているか。その間ずっと王手をかけていた側は負け
static Repetition repetition(const Game& g, int times) {
  for (int i = g.count - 4; i >= 0; i -= 2) {
    if (g.keys[i] != g.keys[g.count] || --times > 0) continue;
    bool checked = true, checking = true;
    for (int j = g.count; j > i; j -= 2) {
      checked = checked && g.check[j];
      checking = checking && g.check[j - 1];
    }
    return checked == checking ? REP_DRAW : checked ? REP_WIN : REP_LOSE;
  }
  return REP_NONE;
}

// ---------- 自己テスト ----------
static uint32_t perft(Game& g, int depth) {
  uint32_t total = 0;
  forEachMove(g.pos, GEN_ALL, [&](Move m) {
    Undo u;
    if (tryMove(g, m, u)) {
      total += depth <= 1 ? 1 : perft(g, depth - 1);
      takeBack(g, u);
    }
    return false;
  });
  return total;
}

static bool shogiTest(Game& g) {
  gameInit(g);
  const uint64_t key = g.pos.key;
  if (perft(g, 1) != 30 || perft(g, 2) != 900 || perft(g, 3) != 25470) return false;
  if (g.pos.key != key || g.count != 0) return false;

  // 二歩：５筋に歩があるので、歩を打てるのは残りの8筋の、一段目を除く 64 マス
  gameSetup(g, "4k4/9/9/9/9/9/4P4/9/4K4", 0, 1, 0);
  int drops = 0;
  forEachMove(g.pos, GEN_ALL, [&](Move m) {
    if (m & MOVE_DROP) drops += colOf(moveTo(m)) == 4 ? 1000 : 1;
    return false;
  });
  if (drops != 64) return false;

  // 打ち歩詰め：▲１二歩は詰みなので反則。玉が２一に逃げられれば指せる
  const int target = squareOf(1, 8);
  gameSetup(g, "7lk/9/7G1/9/9/9/9/9/4K4", 0, 1, 0);
  if (playMove(g, target | FU << 7 | MOVE_DROP)) return false;
  gameSetup(g, "8k/9/7G1/9/9/9/9/9/4K4", 0, 1, 0);
  if (!playMove(g, target | FU << 7 | MOVE_DROP) || !g.check[1]) return false;

  // 詰み：同じ形で金を打つのは正しい手で、後手に合法手が無くなる
  gameSetup(g, "7lk/9/7G1/9/9/9/9/9/4K4", 0, 0, 1);
  return playMove(g, target | KI << 7 | MOVE_DROP) && !hasLegalMove(g.pos);
}

#endif  // SHOGI_H
