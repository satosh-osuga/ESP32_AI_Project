// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MASTER_H
#define MASTER_H

// 親（T-Display-S3 AMOLED）：審判、画面、自分の思考

#include <Arduino_GFX_Library.h>
#include "Settings.h"
#include "Button.h"
#include "Link.h"
#include "Think.h"

// ---------- 対戦する2つのチップ ----------
enum Chip { CHIP_S3, CHIP_ESP32, CHIP_COUNT };

struct Player {
  const char* name;
  uint16_t color;
  int score;               // この試合の合計
  int wins;                // 通算
  uint32_t lastPlayouts;   // 直近の手で試した回数
  // 以下はラウンドごとの集計
  uint32_t playouts, replies, misses;
  // 今のティックの返事
  bool replied;
  Reply reply;
};

static Player players[CHIP_COUNT] = {
  { "S3", RGB565(0x30, 0xFF, 0x60) },
  { "ESP32", RGB565(0xFF, 0x90, 0x20) },
};

static HardwareSerial& childUart = Serial1;
static LinkParser childParser;
static bool connected = false;
static bool everConnected = false;
static unsigned long pongMs = 0;

// ---------- 状態 ----------
enum Phase { PHASE_PLAY, PHASE_ROUND_END, PHASE_MATCH_END };
static Phase phase = PHASE_PLAY;
static unsigned long phaseMs = 0;     // 今の phase になった時刻
static bool paused = false;           // ボタンでの一時停止
static bool screenOff = false;
static bool running = false;          // 対戦が進んでいるか（一時停止、切断、消灯のどれでもない）
static unsigned long activityMs = 0;  // 最後に操作した時刻

static int match = 1;
static int roundNo = 1;               // 1 か 2
static int draws = 0;
static Board board;                   // 今の盤面。次の手は、この盤面に対して考える
static Board lastBoard;               // 1つ前の盤面。画面は、ここから今の盤面へ動かす
static uint32_t seq = 0;
static unsigned long tickMs = 0;      // 今のティックの始まり
static unsigned long sentMs = 0;      // 今の盤面を配った時刻
static char resultText[32];

static QueueHandle_t replyQueue = nullptr;
static Button playButton = { PLAY_PINS, sizeof(PLAY_PINS), false, false, 0 };

static void deliver(const Reply& reply) {
  xQueueSend(replyQueue, &reply, 0);
}

// 試合ごとに、先にランナーをやるチップを入れ替える
static Side sideOf(int chip) {
  return (match + roundNo + chip) % 2 == 0 ? SIDE_RUNNER : SIDE_GHOSTS;
}

static int chipOf(Side side) {
  return sideOf(CHIP_S3) == side ? CHIP_S3 : CHIP_ESP32;
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;
static const int CELL = 12;
static const int MAZE_X = 2;
static const int MAZE_Y = (SCREEN_HEIGHT - MAZE_HEIGHT * CELL) / 2;
static const int PANEL_X = 380;       // 右の欄。文字の大きさ2で13文字分
static const uint16_t WALL_COLOR = RGB565(0x50, 0x60, 0xA0);
static const uint16_t DOT_COLOR = RGB565(0xE0, 0xD0, 0xB0);
static const uint16_t WEAK_COLOR = RGB565(0x60, 0xA0, 0xFF);
static const int WEAK_BLINK_TICKS = 12;  // 弱っている時間の残りがこれ以下なら点滅

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;
static uint16_t* background = nullptr;  // 壁だけを描いた、画面の上から迷路の幅の分
static const int BACKGROUND_WIDTH = PANEL_X;

static int centerX(int x) {
  return MAZE_X + x * CELL + CELL / 2;
}

static int centerY(int y) {
  return MAZE_Y + y * CELL + CELL / 2;
}

// 壁は、隣り合う壁のマスの中心を結ぶ線で描く
static void backgroundInit() {
  canvas->fillScreen(RGB565_BLACK);
  for (int y = 0; y < MAZE_HEIGHT; y++) {
    for (int x = 0; x < MAZE_WIDTH; x++) {
      if (MAZE[y][x] != '#') continue;
      const bool right = MAZE[y][x + 1] == '#';  // 右端は文字列の終わりなので、壁にならない
      const bool down = y + 1 < MAZE_HEIGHT && MAZE[y + 1][x] == '#';
      canvas->fillRoundRect(centerX(x) - 2, centerY(y) - 2, right ? CELL + 4 : 4, 4, 1, WALL_COLOR);
      if (down) canvas->fillRoundRect(centerX(x) - 2, centerY(y) - 2, 4, CELL + 4, 1, WALL_COLOR);
    }
  }
  for (int y = 0; y < SCREEN_HEIGHT; y++) {
    memcpy(background + y * BACKGROUND_WIDTH, canvas->getFramebuffer() + y * SCREEN_WIDTH, BACKGROUND_WIDTH * 2);
  }
}

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  background = (uint16_t*)ps_malloc(BACKGROUND_WIDTH * SCREEN_HEIGHT * 2);
  if (!canvas->begin() || !background) return false;
  canvas->setTextWrap(false);
  backgroundInit();
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

// ランナー：進む向きを指す矢じり
static void drawRunner(int x, int y, int dir, uint16_t color) {
  const int dx = DIR_X[dir], dy = DIR_Y[dir];
  const int tipX = x + dx * 8, tipY = y + dy * 8;
  const int notchX = x - dx * 3, notchY = y - dy * 3;
  for (int side = -1; side <= 1; side += 2) {
    canvas->fillTriangle(tipX, tipY, notchX, notchY, x - dx * 7 + dy * 7 * side, y - dy * 7 + dx * 7 * side, color);
  }
  canvas->fillCircle(x + dx, y + dy, 2, RGB565_WHITE);
}

// おばけ：進む向きの反対に尾を引く火の玉。巣で待つ間は輪だけ
static void drawGhost(int x, int y, int dir, uint16_t color, bool waiting) {
  if (waiting) {
    canvas->drawCircle(x, y, 5, color);
    return;
  }
  const int dx = DIR_X[dir], dy = DIR_Y[dir];
  canvas->fillTriangle(x + dy * 6, y + dx * 6, x - dy * 6, y - dx * 6, x - dx * 11, y - dy * 11, color);
  canvas->fillCircle(x, y, 6, color);
  canvas->fillRect(x - 4 + dx, y - 2 + dy, 3, 4, RGB565_BLACK);
  canvas->fillRect(x + 1 + dx, y - 2 + dy, 3, 4, RGB565_BLACK);
}

static void drawMaze() {
  for (int y = 0; y < SCREEN_HEIGHT; y++) {
    memcpy(canvas->getFramebuffer() + y * SCREEN_WIDTH, background + y * BACKGROUND_WIDTH, BACKGROUND_WIDTH * 2);
  }

  const int progress = min(millis() - tickMs, TICK_MS);
  const Board& shown = progress < (int)TICK_MS ? lastBoard : board;  // エサは、着いてから消す
  for (int i = 0; i < CELLS; i++) {
    if (!hasDot(shown, i)) continue;
    const int x = centerX(cellX[i]), y = centerY(cellY[i]);
    if (isPower[i]) {
      canvas->fillCircle(x, y, 4, RGB565_WHITE);
    } else {
      canvas->fillRect(x - 1, y - 1, 3, 3, DOT_COLOR);
    }
  }

  for (int a = ACTORS - 1; a >= 0; a--) {
    const int to = board.pos[a];
    const int from = dist[lastBoard.pos[a]][to] == 1 ? lastBoard.pos[a] : to;  // 巣に戻るときは、間を飛ばす
    const int x = centerX(cellX[to]) - (cellX[to] - cellX[from]) * CELL * ((int)TICK_MS - progress) / (int)TICK_MS;
    const int y = centerY(cellY[to]) - (cellY[to] - cellY[from]) * CELL * ((int)TICK_MS - progress) / (int)TICK_MS;
    if (a == 0) {
      drawRunner(x, y, board.dir[a], players[chipOf(SIDE_RUNNER)].color);
      continue;
    }
    uint16_t color = players[chipOf(SIDE_GHOSTS)].color;
    if (board.fright[a] > WEAK_BLINK_TICKS || board.fright[a] / 2 % 2 == 1) color = WEAK_COLOR;
    drawGhost(x, y, board.dir[a], color, board.wait[a] > 0);
  }
}

static void panelText(int y, int size, uint16_t color, const char* format, ...) {
  char text[14];  // 大きさ2で欄に入る13文字まで。長すぎる分は切る
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(PANEL_X, y);
  canvas->print(text);
}

static void drawPanel() {
  canvas->fillRect(PANEL_X, 0, SCREEN_WIDTH - PANEL_X, SCREEN_HEIGHT, RGB565_BLACK);
  panelText(6, 2, RGB565_WHITE, "M%d R%d/2", match, roundNo);
  panelText(28, 2, RGB565_WHITE, "LEFT %d", TICK_LIMIT - board.tick);
  for (int c = 0; c < CHIP_COUNT; c++) {
    const Player& p = players[c];
    const int y = 58 + c * 78;
    panelText(y, 2, p.color, "%-5s %s", p.name, sideOf(c) == SIDE_RUNNER ? "RUNNER" : "GHOSTS");
    panelText(y + 20, 3, RGB565_WHITE, "%d", p.score);
    panelText(y + 48, 2, RGB565_LIGHTGREY, "SIM %u", (unsigned)p.lastPlayouts);
  }
  panelText(218, 2, RGB565_WHITE, "W%d-%d D%d", players[CHIP_S3].wins, players[CHIP_ESP32].wins, draws);
}

// 迷路の中央に重ねる帯。1行は、大きさ2で30文字まで
static void drawBanner(const char* text) {
  const int width = strlen(text) * 12;
  const int x = MAZE_X + (MAZE_WIDTH * CELL - width) / 2;
  const int y = SCREEN_HEIGHT / 2;
  canvas->fillRoundRect(x - 10, y - 18, width + 20, 36, 6, RGB565_BLACK);
  canvas->drawRoundRect(x - 10, y - 18, width + 20, 36, 6, RGB565_WHITE);
  canvas->setTextSize(2);
  canvas->setTextColor(RGB565_WHITE);
  canvas->setCursor(x, y - 7);
  canvas->print(text);
}

static void drawScreen() {
  drawMaze();
  drawPanel();
  if (!connected) {
    drawBanner(everConnected ? "ESP32 LINK LOST" : "WAITING FOR ESP32");
  } else if (paused) {
    drawBanner("PAUSED");
  } else if (phase != PHASE_PLAY && millis() - tickMs >= TICK_MS) {
    drawBanner(resultText);
  }
  canvas->flush();
}

// ---------- 進行 ----------
// 今の盤面を両方に配る。前の盤面への返事は、番号の違いで捨てられる
static void sendBoard() {
  seq++;
  sentMs = millis();
  for (int c = 0; c < CHIP_COUNT; c++) {
    players[c].replied = false;
    const Job job = { seq, sideOf(c), board };
    if (c == CHIP_S3) {
      xQueueOverwrite(jobQueue, &job);
    } else {
      linkSend(childUart, LINK_JOB, &job);
    }
  }
}

// 止まっていた対戦を、今の盤面から動かす
static void resumePlay() {
  lastBoard = board;
  tickMs = millis();
  sendBoard();
}

static void startRound() {
  boardInit(board);
  for (Player& p : players) p.playouts = p.replies = p.misses = 0;
  childParser.crcErrors = 0;
  phase = PHASE_PLAY;
  resumePlay();
}

static void startMatch() {
  roundNo = 1;
  for (Player& p : players) p.score = 0;
  startRound();
}

static void resetAll() {
  match = 1;
  draws = 0;
  paused = false;
  for (Player& p : players) p.wins = p.lastPlayouts = 0;
  startMatch();
}

static void finishRound(int events) {
  const char* reason = events & EVENT_CLEAR ? "clear" : events & EVENT_CAUGHT ? "caught" : "time";
  const Player& runner = players[chipOf(SIDE_RUNNER)];
  const int total = CELLS - ACTORS;
  const int score = total - board.dotsLeft;
  const char* failed = selfTestOk ? "" : " SELF TEST FAILED";
  Serial.printf("match %d round %d | runner=%s | %d/%d %s | %d ticks", match, roundNo, runner.name, score, total, reason,
                board.tick);
  for (const Player& p : players) {
    Serial.printf(" | %s playouts=%u miss=%u", p.name, (unsigned)(p.replies ? p.playouts / p.replies : 0), (unsigned)p.misses);
  }
  Serial.printf(" | crcErr=%u%s\n", (unsigned)childParser.crcErrors, failed);

  phaseMs = millis();
  if (roundNo == 1) {
    phase = PHASE_ROUND_END;
    snprintf(resultText, sizeof(resultText), "%s %s %d/%d", runner.name, reason, score, total);
    return;
  }
  phase = PHASE_MATCH_END;
  Player& s3 = players[CHIP_S3];
  Player& esp = players[CHIP_ESP32];
  const char* result = "DRAW";
  if (s3.score == esp.score) {
    draws++;
  } else {
    Player& winner = s3.score > esp.score ? s3 : esp;
    winner.wins++;
    result = winner.name;
  }
  snprintf(resultText, sizeof(resultText), "%s%s %d-%d", result, s3.score == esp.score ? "" : " WINS", s3.score, esp.score);
  Serial.printf("match %d result: %s | total S3=%d ESP32=%d draw=%d%s\n", match, resultText, s3.wins, esp.wins, draws, failed);
}

static void onReply(int chip, const Reply& reply) {
  Player& p = players[chip];
  if (reply.seq != seq || p.replied) return;
  p.replied = true;
  p.reply = reply;
  p.lastPlayouts = reply.playouts;
  p.playouts += reply.playouts;
  p.replies++;
}

// 返事の手を move に写す。進めない方向が1つでもあれば、何もせずに false
static bool applyReply(const Board& b, Side side, const Reply& reply, uint8_t move[ACTORS]) {
  const int begin = side == SIDE_RUNNER ? 0 : 1;
  const int end = side == SIDE_RUNNER ? 1 : ACTORS;
  for (int a = begin; a < end; a++) {
    if (reply.move[a] >= DIR_COUNT || nextCell[b.pos[a]][reply.move[a]] < 0) return false;
  }
  memcpy(move + begin, reply.move + begin, end - begin);
  return true;
}

static void advance() {
  uint8_t move[ACTORS];
  memcpy(move, board.dir, sizeof(move));  // 返事が無い、または正しくない側は直進（壁なら停止）
  for (int c = 0; c < CHIP_COUNT; c++) {
    Player& p = players[c];
    if (!p.replied || !applyReply(board, sideOf(c), p.reply, move)) p.misses++;
  }

  lastBoard = board;
  const int events = step(board, move);
  if (events & EVENT_DOT) players[chipOf(SIDE_RUNNER)].score++;

  // 画面の転送で遅れた分は次のティックで取り戻し、動きの速さをそろえる
  tickMs += TICK_MS;
  if (millis() - tickMs > TICK_MS / 2) tickMs = millis();
  if (events & EVENT_END) {
    finishRound(events);
  } else {
    sendBoard();
  }
}

// ティックの時間が過ぎ、両方の返事が揃ったら進める。揃わなくても、配ってからティックの時間だけは待つ
static bool tickDone() {
  if (millis() - tickMs < TICK_MS) return false;
  return (players[CHIP_S3].replied && players[CHIP_ESP32].replied) || millis() - sentMs >= TICK_MS;
}

static void repliesPoll() {
  static unsigned long pingMs = 0;
  while (linkPoll(childUart, childParser)) {
    if (childParser.buf[2] == LINK_REPLY) {
      Reply reply;
      memcpy(&reply, childParser.buf + LINK_HEADER, sizeof(reply));
      onReply(CHIP_ESP32, reply);
    } else if (childParser.buf[2] == LINK_PONG) {
      pongMs = millis();
      if (!connected) Serial.println("ESP32 connected");
      connected = everConnected = true;
    }
  }
  if (millis() - pingMs >= PING_INTERVAL_MS) {
    pingMs = millis();
    linkSend(childUart, LINK_PING);
  }
  if (connected && millis() - pongMs >= PONG_TIMEOUT_MS) {
    connected = false;
    Serial.println("ESP32 disconnected (no reply)");
  }

  Reply reply;
  while (xQueueReceive(replyQueue, &reply, 0) == pdTRUE) onReply(CHIP_S3, reply);
}

// 短押し（離したとき）は一時停止と再開、長押しは最初から。消灯中は、点灯するだけ
static void buttonPoll() {
  static unsigned long pressMs = 0;
  static bool handled = true;  // 今の押下は処理済み（起動時に押されていた分を含む）
  if (buttonChanged(playButton)) {
    activityMs = millis();
    if (playButton.pressed) {
      pressMs = millis();
      handled = screenOff;
      if (screenOff) {
        screenOff = false;
        panel->setBrightness(BRIGHTNESS_NORMAL);
      }
    } else if (!handled) {
      paused = !paused;
    }
  }
  if (playButton.pressed && !handled && millis() - pressMs >= LONG_PRESS_MS) {
    handled = true;
    resetAll();
  }
}

static void roleSetup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  buttonInit(playButton);

  replyQueue = xQueueCreate(2, sizeof(Reply));
  if (!displayInit() || !replyQueue || !thinkBegin()) {
    Serial.println("Display or memory init failed");
    while (true) delay(1000);
  }
  linkBegin(childUart, CHILD_RX_PIN, CHILD_TX_PIN);
  seq = esp_random();  // 親だけが再起動したとき、子に残っている前回の返事と番号が重ならないようにする
  activityMs = millis();
  resetAll();
}

static void roleLoop() {
  buttonPoll();
  repliesPoll();

  const bool wasRunning = running;
  running = connected && !paused && !screenOff;
  if (running && phase == PHASE_PLAY) {
    if (!wasRunning) {
      resumePlay();
    } else if (tickDone()) {
      advance();
    }
  } else if (running && millis() - phaseMs >= (phase == PHASE_ROUND_END ? ROUND_SHOW_MS : MATCH_SHOW_MS)) {
    if (phase == PHASE_ROUND_END) {
      roundNo = 2;
      startRound();
    } else {
      match++;
      startMatch();
    }
  }

  if (!screenOff && millis() - activityMs >= OFF_MS) {
    screenOff = true;
    // パネルのスリープ（displayOff）は、displayOn で戻しても画面がつかないことがあるので使わない
    canvas->fillScreen(RGB565_BLACK);
    canvas->flush();
    panel->setBrightness(0);
    Serial.println("Screen off");
  }

  static unsigned long flushMs = 0;
  const bool moving = running && (phase == PHASE_PLAY || millis() - tickMs < TICK_MS);
  if (!screenOff && (moving || millis() - flushMs >= IDLE_FLUSH_MS)) {
    drawScreen();
    flushMs = millis();
  }
  delay(1);
}

#endif  // MASTER_H
