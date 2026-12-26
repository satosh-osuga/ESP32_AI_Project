// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef LINK_H
#define LINK_H

// 親と子の UART の通信形式：A5 5A、種類(1)、本体の長さ(2)、本体、CRC32(4)。CRC は種類から本体の終わりまで

#include <Arduino.h>
#include <esp_rom_crc.h>
#include "Wave.h"

// 3〜6 は Project13、14 が使う番号なので避ける（片方だけ書き換えたときに、取り違えないようにする）
enum LinkType : uint8_t { LINK_PING = 1, LINK_PONG = 2, LINK_REQUEST = 7, LINK_FRAME = 8 };

struct Request {
  uint32_t seq;
  uint32_t timebase;    // TIMEBASES の番号
  uint32_t channels;    // 測るチャンネル（CHANNEL_NAMES の番号）
};

struct Frame {
  uint32_t seq;
  uint8_t timebase;
  uint8_t channels;     // 測ったチャンネル。測っていない方の mv は 0
  uint8_t triggered;    // トリガー点は、mv[0] の TRIGGER_POINT
  uint8_t triggerFraction;  // レベルを横切ったのが、トリガー点よりどれだけ前か（1点の 1/256 単位）
  uint32_t intervalNs;  // 1チャンネル当たりの、実測したサンプル間隔
  uint16_t mv[CHANNELS][POINTS];  // ADC の入力の電圧
};

const uint8_t LINK_SYNC0 = 0xA5;
const uint8_t LINK_SYNC1 = 0x5A;
const size_t LINK_HEADER = 5;
const size_t LINK_MAX_FRAME = LINK_HEADER + sizeof(Frame) + 4;
const unsigned long LINK_GAP_MS = 200;  // 途中で途切れたフレームを捨てるまでの時間

struct LinkParser {
  uint8_t buf[LINK_MAX_FRAME];
  size_t pos;
  uint32_t crcErrors;
  unsigned long lastMs;
  uint8_t rx[128];  // まとめて読んだ分。1バイトずつ読むと、排他の手間で計算の時間を大きく奪う
  size_t rxPos, rxLen;
};

// 種類ごとの本体の長さ。知らない種類は -1
static int linkBodySize(uint8_t type) {
  switch (type) {
    case LINK_PING:
    case LINK_PONG: return 0;
    case LINK_REQUEST: return sizeof(Request);
    case LINK_FRAME: return sizeof(Frame);
    default: return -1;
  }
}

static size_t linkBuild(uint8_t* buf, LinkType type, const void* body) {
  const uint16_t len = linkBodySize(type);
  buf[0] = LINK_SYNC0;
  buf[1] = LINK_SYNC1;
  buf[2] = type;
  memcpy(buf + 3, &len, 2);
  if (len > 0) memcpy(buf + LINK_HEADER, body, len);
  const uint32_t crc = esp_rom_crc32_le(0, buf + 2, LINK_HEADER - 2 + len);
  memcpy(buf + LINK_HEADER + len, &crc, 4);
  return LINK_HEADER + len + 4;
}

// loop のタスクだけから呼ぶ
static void linkSend(HardwareSerial& uart, LinkType type, const void* body = nullptr) {
  static uint8_t buf[LINK_MAX_FRAME];
  uart.write(buf, linkBuild(buf, type, body));
}

// 1バイト渡す。正しいフレームが揃ったら true（種類は buf[2]、本体は buf + LINK_HEADER）
static bool linkFeed(LinkParser& p, uint8_t b) {
  if (p.pos == 0 && b != LINK_SYNC0) return false;
  if (p.pos == 1 && b != LINK_SYNC1) {
    p.pos = b == LINK_SYNC0 ? 1 : 0;
    return false;
  }
  p.buf[p.pos++] = b;
  if (p.pos < LINK_HEADER) return false;

  uint16_t len;
  memcpy(&len, p.buf + 3, 2);
  if (p.pos == LINK_HEADER && len != linkBodySize(p.buf[2])) {
    p.pos = 0;
    return false;
  }
  if (p.pos < LINK_HEADER + len + 4) return false;

  p.pos = 0;
  uint32_t crc;
  memcpy(&crc, p.buf + LINK_HEADER + len, 4);
  if (crc == esp_rom_crc32_le(0, p.buf + 2, LINK_HEADER - 2 + len)) return true;
  p.crcErrors++;
  return false;
}

// 届いている分を読む。フレームが1つ揃うたびに true を返すので、false になるまで繰り返し呼ぶ
static bool linkPoll(HardwareSerial& uart, LinkParser& p) {
  while (true) {
    while (p.rxPos < p.rxLen) {
      if (linkFeed(p, p.rx[p.rxPos++])) return true;
    }
    const int ready = uart.available();
    if (ready <= 0) break;
    p.rxPos = 0;
    p.rxLen = uart.read(p.rx, min((size_t)ready, sizeof(p.rx)));
    p.lastMs = millis();
    if (p.rxLen == 0) break;
  }
  if (p.pos > 0 && millis() - p.lastMs >= LINK_GAP_MS) p.pos = 0;
  return false;
}

static void linkBegin(HardwareSerial& uart, int rxPin, int txPin) {
  uart.setRxBufferSize(2 * LINK_MAX_FRAME);  // begin より前に呼ぶ。画面の転送中（約 34ms）に、1フレームが丸ごと届く
  uart.setTxBufferSize(2 * LINK_MAX_FRAME);  // 送り終わるのを待たない
  uart.begin(LINK_BAUD, SERIAL_8N1, rxPin, txPin);
  uart.setRxFIFOFull(64);  // 既定の 120 では、2Mbps で FIFO（128バイト）があふれるまで 40us しかない
}

#endif  // LINK_H
