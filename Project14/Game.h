// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef GAME_H
#define GAME_H

// 迷路、盤面、ルール（親と子で共通）。Arduino の機能に依存しない

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// ========== ルールの調整値（両方のボードで合わせる） ==========
const int TICK_LIMIT = 600;        // これだけ進んだら、時間切れでラウンド終了
const int POWER_TICKS = 40;        // パワーエサの効き目。この間、おばけは2ティックに1回しか動けない
const int NEST_TICKS = 20;         // 撃退されたおばけが、巣で待つ時間
const int GHOST_REST_INTERVAL = 8;  // 通常のおばけは、この回数に1回休む。小さいほど、ランナーが有利になる

// ========== 迷路 ==========
// # 壁、. エサ、o パワーエサ、G 巣（おばけの出発点）、R ランナーの出発点
const int MAZE_WIDTH = 31;
const int MAZE_HEIGHT = 19;
constexpr char MAZE[MAZE_HEIGHT][MAZE_WIDTH + 1] = {
  "###############################",
  "#.............................#",
  "#.#.#####.###.#.#.###.#####.#.#",
  "#o#...........#.#...........#o#",
  "#.###.###.#.#.#.#.#.#.###.###.#",
  "#.........#.#.....#.#.........#",
  "#.#####.###.#######.###.#####.#",
  "#.........#.........#.........#",
  "#.#######.#.###.###.#.#######.#",
  "#.....#......G.G.G......#.....#",
  "###.#.#.###.#.###.#.###.#.#.###",
  "#...#.......#.....#.......#...#",
  "#.#.#.###.#.#.###.#.#.###.#.#.#",
  "#.#.#.#...#.#.....#.#...#.#.#.#",
  "#.#.#.#.###.###.###.###.#.#.#.#",
  "#o....#........R........#....o#",
  "#.#.###.#####.###.#####.###.#.#",
  "#.............................#",
  "###############################",
};

constexpr int countCells() {
  int n = 0;
  for (int y = 0; y < MAZE_HEIGHT; y++) {
    for (int x = 0; x < MAZE_WIDTH; x++) n += MAZE[y][x] != '#';
  }
  return n;
}

const int CELLS = countCells();  // 通路のマスの数。位置は、左上から数えた通路の番号で表す
const int DOT_WORDS = (CELLS + 31) / 32;

enum Dir : uint8_t { DIR_UP, DIR_LEFT, DIR_DOWN, DIR_RIGHT, DIR_COUNT, DIR_STAY = DIR_COUNT };
static const int8_t DIR_X[] = { 0, -1, 0, 1 };
static const int8_t DIR_Y[] = { -1, 0, 1, 0 };

static int opposite(int dir) {
  return dir ^ 2;
}

// 動くもの。0 がランナー、1 から先がおばけ
const int GHOSTS = 3;
const int ACTORS = 1 + GHOSTS;

static uint8_t cellX[CELLS], cellY[CELLS];
static int16_t nextCell[CELLS][DIR_COUNT];  // 隣のマス。壁なら -1
static uint8_t* dist[CELLS];                // 全マス間の最短距離。dist[a][b]、合わせて約 94KB
static bool isPower[CELLS];
static uint16_t startCell[ACTORS];

// dist は、ESP32 の静的変数の領域に入りきらないので、1行ずつ確保する（小さい単位なら、S3 でも内部 RAM になる）
static bool mazeInit() {
  static int16_t cellAt[MAZE_HEIGHT][MAZE_WIDTH];
  int n = 0, ghost = 1;
  for (int y = 0; y < MAZE_HEIGHT; y++) {
    for (int x = 0; x < MAZE_WIDTH; x++) {
      const char c = MAZE[y][x];
      cellAt[y][x] = c == '#' ? -1 : n;
      if (c == '#') continue;
      cellX[n] = x;
      cellY[n] = y;
      isPower[n] = c == 'o';
      if (c == 'R') startCell[0] = n;
      if (c == 'G') startCell[ghost++] = n;
      n++;
    }
  }
  for (int i = 0; i < CELLS; i++) {
    for (int d = 0; d < DIR_COUNT; d++) nextCell[i][d] = cellAt[cellY[i] + DIR_Y[d]][cellX[i] + DIR_X[d]];
  }

  static uint16_t queue[CELLS];
  for (int from = 0; from < CELLS; from++) {
    int head = 0, tail = 0;
    dist[from] = (uint8_t*)malloc(CELLS);
    if (!dist[from]) return false;
    memset(dist[from], 0xFF, CELLS);  // 0xFF は、まだ着いていないマス
    dist[from][from] = 0;
    queue[tail++] = from;
    while (head < tail) {
      const int c = queue[head++];
      for (int to : nextCell[c]) {
        if (to < 0 || dist[from][to] != 0xFF) continue;
        dist[from][to] = dist[from][c] + 1;
        queue[tail++] = to;
      }
    }
  }
  return true;
}

// ========== 盤面 ==========
// そのまま UART で送る（どちらのチップも、リトルエンディアンで構造体の並びも同じ）
struct Board {
  uint32_t dots[DOT_WORDS];
  uint16_t dotsLeft;
  uint16_t tick;
  uint16_t pos[ACTORS];
  uint8_t dir[ACTORS];
  uint8_t fright[ACTORS];  // 弱っている残り時間（0 はランナーの分で、使わない）
  uint8_t wait[ACTORS];    // 巣で待つ残り時間（同上）
};
static_assert(sizeof(Board) == DOT_WORDS * 4 + 4 + ACTORS * 5, "Board has padding");

static bool hasDot(const Board& b, int cell) {
  return b.dots[cell >> 5] >> (cell & 31) & 1;
}

static void boardInit(Board& b) {
  memset(&b, 0, sizeof(b));
  for (int i = 0; i < CELLS; i++) {
    const char c = MAZE[cellY[i]][cellX[i]];
    if (c != '.' && c != 'o') continue;
    b.dots[i >> 5] |= 1UL << (i & 31);
    b.dotsLeft++;
  }
  for (int a = 0; a < ACTORS; a++) {
    b.pos[a] = startCell[a];
    b.dir[a] = DIR_LEFT;
  }
}

// 次のティックで動けるか
static bool canMove(const Board& b, int actor) {
  if (actor == 0) return true;
  if (b.wait[actor] > 0) return false;
  return b.fright[actor] > 0 ? b.tick % 2 == 0 : (b.tick + 1) % GHOST_REST_INTERVAL != 0;
}

enum Event : uint8_t { EVENT_DOT = 1, EVENT_REPEL = 2, EVENT_CLEAR = 4, EVENT_CAUGHT = 8, EVENT_TIME = 16 };
const int EVENT_END = EVENT_CLEAR | EVENT_CAUGHT | EVENT_TIME;

// 全員が同時に1マス進む。起きたこと（Event の組み合わせ）を返す
static int step(Board& b, const uint8_t move[ACTORS]) {
  int events = 0;
  uint16_t from[ACTORS];
  for (int a = 0; a < ACTORS; a++) {
    from[a] = b.pos[a];
    if (move[a] < DIR_COUNT && canMove(b, a) && nextCell[from[a]][move[a]] >= 0) {
      b.pos[a] = nextCell[from[a]][move[a]];
      b.dir[a] = move[a];
    }
    if (b.wait[a] > 0) b.wait[a]--;
    if (b.fright[a] > 0) b.fright[a]--;
  }
  b.tick++;

  const int cell = b.pos[0];
  if (hasDot(b, cell)) {
    b.dots[cell >> 5] &= ~(1UL << (cell & 31));
    b.dotsLeft--;
    events |= EVENT_DOT;
    for (int g = 1; g < ACTORS && isPower[cell]; g++) {
      if (b.wait[g] == 0) b.fright[g] = POWER_TICKS;
    }
  }
  if (b.dotsLeft == 0) return events | EVENT_CLEAR;

  for (int g = 1; g < ACTORS; g++) {
    const bool swapped = b.pos[g] == from[0] && from[g] == cell;
    if (b.wait[g] > 0 || (b.pos[g] != cell && !swapped)) continue;
    if (b.fright[g] == 0) return events | EVENT_CAUGHT;
    events |= EVENT_REPEL;
    b.pos[g] = startCell[g];
    b.fright[g] = 0;
    b.wait[g] = NEST_TICKS;
  }
  return b.tick >= TICK_LIMIT ? events | EVENT_TIME : events;
}

// ========== 自己テスト ==========
static bool mazeTest() {
  int power = 0;
  for (int y = 0; y < MAZE_HEIGHT; y++) {
    for (int x = 0; x < MAZE_WIDTH; x++) {
      if ((MAZE[y][x] == '#') != (MAZE[y][MAZE_WIDTH - 1 - x] == '#')) return false;  // 左右対称
      if (MAZE[y][x] == '#') continue;
      power += MAZE[y][x] == 'o';
      if (MAZE[y + 1][x] != '#' && MAZE[y][x + 1] != '#' && MAZE[y + 1][x + 1] != '#') return false;  // 2マス幅の広場
    }
  }
  for (int i = 0; i < CELLS; i++) {
    int exits = 0;
    for (int to : nextCell[i]) exits += to >= 0;
    if (exits < 2 || dist[0][i] == 0xFF) return false;  // 行き止まり、つながっていない通路
  }
  Board b;
  boardInit(b);
  return power == 4 && b.dotsLeft == CELLS - ACTORS;
}

static bool contactTest() {
  const uint8_t meet[ACTORS] = { DIR_RIGHT, DIR_LEFT, DIR_STAY, DIR_STAY };
  Board b;
  boardInit(b);
  b.pos[1] = b.pos[0] + 2;  // 出発点の右隣は通路なので、同じ段の番号は連続する
  Board c = b;
  if (!(step(c, meet) & EVENT_CAUGHT)) return false;  // 同じマス
  c = b;
  c.pos[1] = b.pos[0] + 1;
  if (!(step(c, meet) & EVENT_CAUGHT)) return false;  // すれ違い
  c = b;
  c.pos[1] = b.pos[0] + 3;
  if (step(c, meet) != EVENT_DOT) return false;       // 隣り合うだけなら接触しない

  c = b;
  c.fright[1] = 10;
  if (step(c, meet) != (EVENT_DOT | EVENT_REPEL)) return false;
  if (c.pos[1] != startCell[1] || c.wait[1] != NEST_TICKS || c.fright[1] != 0) return false;
  c.pos[0] = startCell[1];
  const uint8_t stay[ACTORS] = { DIR_STAY, DIR_STAY, DIR_STAY, DIR_STAY };
  for (int i = 1; i < NEST_TICKS; i++) {
    if (step(c, stay) != 0) return false;             // 巣で待つ間は接触しない
  }
  if (!(step(c, stay) & EVENT_CAUGHT)) return false;  // 出てきた後は通常

  int power = 0;
  while (!isPower[power]) power++;
  c = b;
  c.pos[0] = nextCell[power][DIR_DOWN];
  c.wait[2] = 5;
  const uint8_t up[ACTORS] = { DIR_UP, DIR_STAY, DIR_STAY, DIR_STAY };
  step(c, up);
  if (c.fright[1] != POWER_TICKS || c.fright[2] != 0) return false;  // 巣で待つおばけには効かない
  c.tick = 10;
  if (!canMove(c, 1)) return false;
  c.tick = 11;
  if (canMove(c, 1)) return false;
  c.fright[1] = 0;
  if (!canMove(c, 1)) return false;
  c.tick = GHOST_REST_INTERVAL - 1;
  return !canMove(c, 1);
}

#endif  // GAME_H
