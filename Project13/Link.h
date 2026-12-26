// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef LINK_H
#define LINK_H

// 親と子の UART の通信形式：A5 5A、種類(1)、hop(1)、本体の長さ(2)、本体、CRC32(4)。CRC は種類から本体の終わりまで
// 子は数珠つなぎ（親 ─ 子1 ─ 子2 ─ 子3）。hop は、親からの PING と JOB では、あと何枚先か（0 なら自分宛て）、
// 子からの PONG と RESULT では、中継された回数（親から見て、0 なら1枚目の子）

#include <Arduino.h>
#include <esp_rom_crc.h>
#include "Mandel.h"

enum LinkType : uint8_t { LINK_PING = 1, LINK_PONG, LINK_JOB, LINK_RESULT };

const uint8_t LINK_SYNC0 = 0xA5;
const uint8_t LINK_SYNC1 = 0x5A;
const size_t LINK_HEADER = 6;
const size_t LINK_MAX_FRAME = LINK_HEADER + sizeof(Result) + 4;
const unsigned long LINK_GAP_MS = 200;  // 途中で途切れたフレームを捨てるまでの時間
const int CHILD_COUNT = 3;               // つなげる子の最大数
// 先渡しした結果の全部（3個 × 3枚 × 2160 = 19.4KB）に、送信側の管理領域と折り返しの空き（約 2.5KB）を足しても入る大きさ。
// 2Mbps は毎ミリ秒 200 バイトなので、親の画面の転送（56ms で 11.2KB）の間も受信があふれない
const size_t LINK_BUFFER = (PREFETCH * CHILD_COUNT + 2) * LINK_MAX_FRAME;

struct LinkParser {
  uint8_t buf[LINK_MAX_FRAME];
  size_t pos;
  uint32_t crcErrors;
  unsigned long lastMs;
  uint8_t rx[256];  // まとめて読んだ分。1バイトずつ読むと、排他の手間で計算の時間を大きく奪う
  size_t rxPos, rxLen;
};

// 種類ごとの本体の長さ。知らない種類は -1
static int linkBodySize(uint8_t type) {
  switch (type) {
    case LINK_PING:
    case LINK_PONG: return 0;
    case LINK_JOB: return sizeof(Job);
    case LINK_RESULT: return sizeof(Result);
    default: return -1;
  }
}

// CRC を付けて、フレームの長さを返す
static size_t linkSeal(uint8_t* buf) {
  uint16_t len;
  memcpy(&len, buf + 4, 2);
  const uint32_t crc = esp_rom_crc32_le(0, buf + 2, LINK_HEADER - 2 + len);
  memcpy(buf + LINK_HEADER + len, &crc, 4);
  return LINK_HEADER + len + 4;
}

static size_t linkBuild(uint8_t* buf, LinkType type, uint8_t hop, const void* body) {
  const uint16_t len = linkBodySize(type);
  buf[0] = LINK_SYNC0;
  buf[1] = LINK_SYNC1;
  buf[2] = type;
  buf[3] = hop;
  memcpy(buf + 4, &len, 2);
  if (len > 0) memcpy(buf + LINK_HEADER, body, len);
  return linkSeal(buf);
}

// 受け取った正しいフレームを、中継用に書き換えて長さを返す。中継しないもの（自分宛て、向きと種類が合わない）は 0
static size_t linkRelay(uint8_t* buf, bool down) {
  const bool fromMaster = buf[2] == LINK_PING || buf[2] == LINK_JOB;
  if (fromMaster != down || (down && buf[3] == 0)) return 0;
  buf[3] += down ? -1 : 1;
  return linkSeal(buf);
}

// 1フレームを1回の write で送る。write は排他されるので、2つのタスクから呼んでも混ざらない
static void linkSend(HardwareSerial& uart, LinkType type, uint8_t hop, const void* body = nullptr) {
  uint8_t buf[LINK_MAX_FRAME];
  uart.write(buf, linkBuild(buf, type, hop, body));
}

// 1バイト渡す。正しいフレームが揃ったら true（種類は buf[2]、hop は buf[3]、本体は buf + LINK_HEADER）
static bool linkFeed(LinkParser& p, uint8_t b) {
  if (p.pos == 0 && b != LINK_SYNC0) return false;
  if (p.pos == 1 && b != LINK_SYNC1) {
    p.pos = b == LINK_SYNC0 ? 1 : 0;
    return false;
  }
  p.buf[p.pos++] = b;
  if (p.pos < LINK_HEADER) return false;

  uint16_t len;
  memcpy(&len, p.buf + 4, 2);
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
  uart.setRxBufferSize(LINK_BUFFER);  // begin より前に呼ぶ
  // 計算タスクが、送り終わるのを待たずに次を計算できるようにする。write が待つと、排他で中継と受信も止まる
  uart.setTxBufferSize(LINK_BUFFER);
  uart.begin(LINK_BAUD, SERIAL_8N1, rxPin, txPin);
  uart.setRxFIFOFull(64);  // 既定の 120 では、2Mbps で FIFO（128バイト）があふれるまで 40us しかない
}

#endif  // LINK_H
