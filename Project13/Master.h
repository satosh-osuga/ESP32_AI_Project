// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MASTER_H
#define MASTER_H

// 親（T-Display-S3 AMOLED）：タイルの割り振り、自分の計算、画面

#include <Arduino_GFX_Library.h>
#include "Settings.h"
#include "Button.h"
#include "Mandel.h"
#include "Link.h"

// ---------- 子 ----------
struct Child {
  const char* name;
  uint32_t tint;  // 担当したタイルの色（0xRRGGBB）
  bool connected;
  unsigned long pongMs;
};

// 親に近い順。UART は1枚目の子とだけつなぎ、その先は子が中継する
static Child children[CHILD_COUNT] = {
  { "E1", 0xFF9020 },
  { "E2", 0x40A0FF },
  { "E3", 0xD58CFF },
};
static LinkParser parser;

// 計算役の番号は、0 が S3 自身、1 から先が children の順
const int WORKER_COUNT = 1 + CHILD_COUNT;
const uint32_t S3_TINT = 0x30FF60;

static bool anyChild() {
  for (const Child& c : children) {
    if (c.connected) return true;
  }
  return false;
}

// ---------- 見どころ ----------
struct Place {
  const char* name;
  double x, y, width;  // 中心と横幅。width / 536 が 6e-8（Q28 で 16）より小さいと、粗くなる
  uint16_t maxIter;
};

static const Place PLACES[] = {
  { "full", -0.75, 0.0, 5.6, 2000 },
  { "seahorse", -0.7453, 0.1127, 0.0065, 1500 },
  { "elephant", 0.2825, 0.0095, 0.02, 1000 },
  { "minibrot", -1.7548777, 0.0, 0.06, 1000 },
  { "deep spiral", -0.743643887, 0.131825904, 0.00006, 2000 },
};
const int PLACE_COUNT = sizeof(PLACES) / sizeof(PLACES[0]);

// ---------- 状態 ----------
enum Mode { MODE_S3, MODE_ESP32, MODE_ALL };  // MODE_ESP32 は、1枚どうしの比較のため E1 だけを使う
static const char* const MODE_NAMES[] = { "S3 only", "ESP32 only", "ALL" };
enum Phase { PHASE_COMPUTE, PHASE_TINT, PHASE_SHOW, PHASE_OFF };
enum TileState : uint8_t { TILE_TODO, TILE_SENT, TILE_DONE };

struct Tile {
  TileState state;
  uint8_t worker;
  unsigned long sentMs;
};

static Tile tiles[TILE_COUNT];
static int doneCount = 0;
static int workerTiles[WORKER_COUNT];
static uint32_t resends = 0;
static int place = 0;
static Mode mode = MODE_S3;
static Phase phase = PHASE_COMPUTE;
static unsigned long phaseMs = 0;     // 今の phase になった時刻（計算中は、最初のジョブを配った時刻）
static unsigned long elapsedMs = 0;   // 完成までの時間
// 場所とモードごとの、直近の計算時間（未計測は 0）。シリアルから s を受け取ると一覧を出す。
// PC がポートを開いている間は USB の割り込みがコア1の時間の約半分を奪うので、閉じて動かした時間を後から読む
static unsigned long recentMs[PLACE_COUNT][MODE_ALL + 1];
static unsigned long s3OnlyMs = 0;    // この場所を S3 だけで計算した時間
static unsigned long activityMs = 0;  // 最後に操作した時刻
static unsigned long flushMs = 0;

static uint8_t* image = nullptr;
static QueueHandle_t resultQueue = nullptr;
static Button nextButton = { NEXT_PINS, sizeof(NEXT_PINS), false, false, 0 };

static void deliver(const Result& result) {
  xQueueSend(resultQueue, &result, portMAX_DELAY);
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;
static uint16_t normalPalette[256];
static uint16_t tintPalette[WORKER_COUNT][256];

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  if (!canvas->begin()) return false;
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

static void paletteInit() {
  for (int v = 0; v < 256; v++) {
    const float t = v * 0.1f;
    normalPalette[v] = v == 0 ? RGB565_BLACK
                              : RGB565((int)(127.5f + 127.5f * sinf(t + 4)), (int)(127.5f + 127.5f * sinf(t + 5)),
                                       (int)(127.5f + 127.5f * sinf(t)));
    const float shade = v == 0 ? 0.15f : 0.65f + 0.35f * sinf(t);
    for (int w = 0; w < WORKER_COUNT; w++) {
      const uint32_t c = w == 0 ? S3_TINT : children[w - 1].tint;
      tintPalette[w][v] = RGB565((int)((c >> 16) * shade), (int)((c >> 8 & 0xFF) * shade), (int)((c & 0xFF) * shade));
    }
  }
}

static void drawTile(int tile, const uint16_t* palette) {
  const int offset = tile * TILE_PIXELS;
  uint16_t* out = canvas->getFramebuffer() + offset;  // 画像は画面の左上から同じ幅で置く
  for (int i = 0; i < TILE_PIXELS; i++) out[i] = palette[image[offset + i]];
}

static void flushScreen() {
  const unsigned long ms = phase == PHASE_COMPUTE ? millis() - phaseMs : elapsedMs;
  char text[80];
  int n = snprintf(text, sizeof(text), "%s %.2fs S3:%d", MODE_NAMES[mode], ms / 1000.0, workerTiles[0]);
  bool shown = false;
  for (int i = 0; i < CHILD_COUNT; i++) {
    const Child& c = children[i];
    if (!c.connected && workerTiles[1 + i] == 0) continue;
    n += snprintf(text + n, sizeof(text) - n, " %s:%d", c.name, workerTiles[1 + i]);
    shown = true;
  }
  if (!shown) n += snprintf(text + n, sizeof(text) - n, " no link");
  if (mode == MODE_ALL && phase != PHASE_COMPUTE) {
    snprintf(text + n, sizeof(text) - n, " x%.2f", (double)s3OnlyMs / elapsedMs);
  }
  canvas->fillRect(0, IMAGE_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT - IMAGE_HEIGHT, RGB565_BLACK);
  canvas->setTextSize(2);
  canvas->setTextColor(RGB565_WHITE);
  canvas->setCursor(4, IMAGE_HEIGHT + 5);
  canvas->print(text);
  canvas->flush();
  flushMs = millis();
}

// ---------- 割り振り ----------
// モードの対象の計算役か。使える子がいなくなったら、どのモードでも S3 が引き受けて完成させる
static bool participates(int worker) {
  if (worker == 0) return mode != MODE_ESP32 || !children[0].connected;
  return (mode == MODE_ALL || (mode == MODE_ESP32 && worker == 1)) && children[worker - 1].connected;
}

static bool sendJob(int worker, int tile) {
  const Place& p = PLACES[place];
  Job job;
  job.frame = currentFrame;
  job.tile = tile;
  job.maxIter = p.maxIter;
  job.step = lround(p.width / IMAGE_WIDTH * (1 << 28));
  job.x0 = lround(p.x * (1 << 28)) - job.step * (IMAGE_WIDTH / 2);
  job.y0 = lround(p.y * (1 << 28)) + job.step * (IMAGE_HEIGHT / 2 - tile * TILE_ROWS);
  if (worker == 0) return xQueueSend(jobQueue, &job, 0) == pdTRUE;
  linkSend(Serial1, LINK_JOB, worker - 1, &job);
  return true;
}

static void dispatch() {
  for (int w = 0; w < WORKER_COUNT; w++) {
    if (!participates(w)) continue;
    int outstanding = 0;
    for (const Tile& t : tiles) outstanding += t.state == TILE_SENT && t.worker == w;
    for (int i = 0; i < TILE_COUNT && outstanding < PREFETCH; i++) {
      if (tiles[i].state != TILE_TODO) continue;
      if (!sendJob(w, i)) break;
      tiles[i] = { TILE_SENT, (uint8_t)w, millis() };
      outstanding++;
    }
  }
}

static void startFrame() {
  currentFrame = currentFrame + 1;  // 前のフレームの計算と結果は、番号の違いで捨てられる
  for (Tile& t : tiles) t.state = TILE_TODO;
  for (int& n : workerTiles) n = 0;
  parser.crcErrors = 0;
  doneCount = 0;
  resends = 0;
  phase = PHASE_COMPUTE;
  phaseMs = millis();
  canvas->fillScreen(RGB565_BLACK);
  flushScreen();
  phaseMs = millis();
  dispatch();
}

static void finishFrame() {
  elapsedMs = max(millis() - phaseMs, 1UL);
  phase = PHASE_TINT;
  phaseMs = millis();
  recentMs[place][mode] = elapsedMs;
  if (mode == MODE_S3) s3OnlyMs = elapsedMs;
  flushScreen();

  Serial.printf("%s | %s | %lu ms | S3=%d", PLACES[place].name, MODE_NAMES[mode], elapsedMs, workerTiles[0]);
  for (int i = 0; i < CHILD_COUNT; i++) Serial.printf(" %s=%d", children[i].name, workerTiles[1 + i]);
  Serial.printf(" | crcErr=%u resend=%u | image=%08x%s\n", (unsigned)parser.crcErrors, (unsigned)resends,
                (unsigned)esp_rom_crc32_le(0, image, IMAGE_WIDTH * IMAGE_HEIGHT), selfTestOk ? "" : " SELF TEST FAILED");
}

static void onResult(int worker, const Result& r) {
  if (phase != PHASE_COMPUTE || r.frame != currentFrame || r.tile >= TILE_COUNT) return;
  if (tiles[r.tile].state == TILE_DONE) return;
  memcpy(image + r.tile * TILE_PIXELS, r.pixels, TILE_PIXELS);
  tiles[r.tile].state = TILE_DONE;
  workerTiles[worker]++;
  drawTile(r.tile, tintPalette[worker]);
  if (++doneCount == TILE_COUNT) finishFrame();
}

static void disconnect(int worker, const char* reason) {
  Child& c = children[worker - 1];
  c.connected = false;
  Serial.printf("%s disconnected (%s)\n", c.name, reason);
  if (phase != PHASE_COMPUTE) return;
  for (Tile& t : tiles) {
    if (t.state != TILE_SENT || t.worker != worker) continue;
    t.state = TILE_TODO;
    resends++;
  }
}

static void childrenPoll() {
  static unsigned long pingMs = 0;
  const bool ping = millis() - pingMs >= PING_INTERVAL_MS;
  if (ping) pingMs = millis();

  while (linkPoll(Serial1, parser)) {
    const uint8_t hop = parser.buf[3];
    if (hop >= CHILD_COUNT) continue;
    if (parser.buf[2] == LINK_RESULT) {
      onResult(1 + hop, *(const Result*)(parser.buf + LINK_HEADER));
    } else if (parser.buf[2] == LINK_PONG) {
      Child& c = children[hop];
      c.pongMs = millis();
      if (!c.connected) Serial.printf("%s connected\n", c.name);
      c.connected = true;
    }
  }

  for (int w = 1; w < WORKER_COUNT; w++) {
    Child& c = children[w - 1];
    if (ping) linkSend(Serial1, LINK_PING, w - 1);

    if (c.connected && millis() - c.pongMs >= PONG_TIMEOUT_MS) disconnect(w, "no reply");
    if (!c.connected || phase != PHASE_COMPUTE) continue;
    for (const Tile& t : tiles) {
      if (t.state == TILE_SENT && t.worker == w && millis() - t.sentMs >= JOB_TIMEOUT_MS) {
        disconnect(w, "job timeout");
        break;
      }
    }
  }
}

// ---------- 進行 ----------
static void startPlace(int next) {
  place = next % PLACE_COUNT;
  mode = MODE_S3;
  startFrame();
}

static void nextFrame() {
  if (mode == MODE_ALL || !anyChild()) {
    startPlace(place + 1);
  } else {
    mode = (Mode)(mode + 1);
    startFrame();
  }
}

static void printRecent() {
  for (int i = 0; i < PLACE_COUNT; i++) {
    const unsigned long* ms = recentMs[i];
    Serial.printf("%s | S3=%lu E1=%lu ALL=%lu ms\n", PLACES[i].name, ms[MODE_S3], ms[MODE_ESP32], ms[MODE_ALL]);
  }
}

static void roleSetup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  buttonInit(nextButton);

  image = (uint8_t*)ps_malloc(IMAGE_WIDTH * IMAGE_HEIGHT);
  resultQueue = xQueueCreate(PREFETCH, sizeof(Result));
  if (!displayInit() || !image || !resultQueue) {
    Serial.println("Display or memory init failed");
    while (true) delay(1000);
  }
  paletteInit();
  linkBegin(Serial1, LINK_RX_PIN, LINK_TX_PIN);
  currentFrame = esp_random();  // 親だけが再起動したとき、子に残っている前回の結果と番号が重ならないようにする
  computeBegin();
  activityMs = millis();
  startPlace(0);
}

static void roleLoop() {
  if (buttonChanged(nextButton) && nextButton.pressed) {
    activityMs = millis();
    if (phase == PHASE_OFF) {
      panel->setBrightness(BRIGHTNESS_NORMAL);
      startPlace(place);
    } else {
      startPlace(place + 1);
    }
  }

  if (Serial.read() == 's') printRecent();

  childrenPoll();
  static Result result;
  while (xQueueReceive(resultQueue, &result, 0) == pdTRUE) onResult(0, result);

  switch (phase) {
    case PHASE_COMPUTE:
      dispatch();
      if (millis() - flushMs >= FLUSH_INTERVAL_MS) flushScreen();
      break;
    case PHASE_TINT:
      if (millis() - phaseMs < TINT_MS) break;
      for (int i = 0; i < TILE_COUNT; i++) drawTile(i, normalPalette);
      phase = PHASE_SHOW;
      phaseMs = millis();
      flushScreen();
      break;
    case PHASE_SHOW:
      if (millis() - phaseMs >= SHOW_MS) nextFrame();
      break;
    case PHASE_OFF:
      break;
  }

  if (phase != PHASE_OFF && millis() - activityMs >= OFF_MS) {
    phase = PHASE_OFF;
    currentFrame = currentFrame + 1;  // 計算中のタイルをやめさせる
    // パネルのスリープ（displayOff）は、displayOn で戻しても画面がつかないことがあるので使わない
    canvas->fillScreen(RGB565_BLACK);
    canvas->flush();
    panel->setBrightness(0);
    Serial.println("Screen off");
  }
  delay(1);
}

#endif  // MASTER_H
