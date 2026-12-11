// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BT_FIRMWARE_H
#define BT_FIRMWARE_H

// 受信係のESP32（Project10）のファームを、UART で更新する。通信の形式は Project10/FwUpdate.h と BtVolume.h。
// FATFS の /BACKUP/esp32fw/ に esp32fw_xxx.bin（xxx はバージョンの3桁の数字。100 が 1.00）を置くと、起動時
// （スリープからの復帰を含む）に受信係を確認できた後で1回、受信係のバージョンと比べて、ファイルのほうが新しい
// （番号が大きい）ときだけ更新する（本体に残った古いファイルで戻らないように。戻すときは USB で書き込む）。
// ファイルが複数あれば一番大きい番号を使う。名前の形が違うファイルは無視する。
// ・Bluetooth 入力モードで起動した場合は、更新の確認（と更新）を終えてから、受信係を使い始める（btFwHoldsBt）。
//   更新が無くても、失敗しても、そのまま Bluetooth 入力モードになる
// ・通常のモードで起動して、送り始める前に Bluetooth 入力モードに入る操作があった場合は、その起動では更新しない
//   （Bluetooth 入力モードで起動して、いったん抜けてから入り直した場合も同じ）
// ・"FW CHECK" に返事が無ければ（更新に対応していない受信係）、何もしない
// ・送る前に、ファイルが受信係のファームで、中のバージョンがファイル名と同じことを確かめる
// ・転送の速度は 460800 bps。失敗した後の再挑戦は 115200 bps
// ・同じファイルで BT_FW_MAX_FAILS 回失敗したら、そのファイルでは更新しない（ファイルの中身が変わるか、
//   update.state を消すと、また試す）。ファイルがおかしい場合や、更新後のバージョンが違う場合は、1回でそうする
// ・結果は /BACKUP/esp32fw/update.log に追記する（大きくなったら update.log.old に移して、書き始める）
// 更新はメインループで少しずつ進めるので、再生・ボタン・Web は動き続ける。送っている間は、Bluetooth 入力モードに
// 切り替えられない（モードを抜けることはできる）。スリープする場合は、中止する（次の起動でやり直す。受信係は前のプログラムのまま）。
// BtVolume.h から include する。

#include <Arduino.h>
#include <FFat.h>
#include <MD5Builder.h>
#include <esp_rom_crc.h>
#include <atomic>
#include <time.h>
#include "BootLog.h"
#include "Display.h"

#define BT_FW_PARENT_DIR "/BACKUP"
#define BT_FW_DIR BT_FW_PARENT_DIR "/esp32fw"
#define BT_FW_LOG_FILE BT_FW_DIR "/update.log"
#define BT_FW_OLD_LOG_FILE BT_FW_DIR "/update.log.old"
#define BT_FW_STATE_FILE BT_FW_DIR "/update.state"  // 失敗した回数："ファイルのMD5 回数"

static const uint32_t BT_FW_BASE_BAUD = 115200;   // 通常の通信速度（BT_UART_BAUD と同じ）
static const uint32_t BT_FW_FAST_BAUD = 460800;   // 転送の速度（1回目）
static const size_t BT_FW_BLOCK_SIZE = 1024;      // 1ブロックのデータ（受信係の FW_BLOCK_SIZE と合わせる）
static const size_t BT_FW_MIN_SIZE = 1024;
static const size_t BT_FW_MAX_SIZE = 0x1E0000;    // 受信係のアプリ領域の大きさ（min_spiffs）
static const size_t BT_FW_LOG_MAX = 8 * 1024;     // ログがこれを超えたら、古いほうに移す
static const int BT_FW_PREPARE_BLOCKS = 8;        // ファイルの確認で、1回に読むブロックの数
static const int BT_FW_MAX_FAILS = 3;             // 同じファイルで失敗を許す回数
static const int BT_FW_BLOCK_RETRIES = 5;         // 1ブロックを送り直す回数
static const uint32_t BT_FW_REQUEST_MS = 500;     // "FW CHECK" "FW BEGIN" を送り直す間隔
static const uint32_t BT_FW_CHECK_TIMEOUT_MS = 10000;   // "FW CHECK" の返事を待つ時間
static const uint32_t BT_FW_BEGIN_TIMEOUT_MS = 15000;   // "FW BEGIN" の返事を待つ時間（受信係の再起動を含む）
static const uint32_t BT_FW_ACK_TIMEOUT_MS = 2000;      // ブロックの返事を待つ時間
static const uint32_t BT_FW_RESULT_TIMEOUT_MS = 20000;  // 全部送ってから、結果を待つ時間
static const uint32_t BT_FW_REBOOT_MS = 2000;           // 結果の後、受信係の再起動を待つ時間
static const uint32_t BT_FW_VERIFY_TIMEOUT_MS = 30000;  // 再起動した受信係の返事を待つ時間

enum BtFwStep {
  BT_FW_OFF,      // 何もしない（この起動の分は終わった）
  BT_FW_WAIT,     // 受信係の確認を待つ
  BT_FW_CHECK,    // 受信係のバージョンを聞く
  BT_FW_PREPARE,  // ファイルを確かめる
  BT_FW_BEGIN,    // 開始を指示して、返事を待つ
  BT_FW_DATA,     // 送っている
  BT_FW_RESULT,   // 書き込みの結果を待つ
  BT_FW_VERIFY,   // 再起動した受信係のバージョンを確かめる
};

enum BtFwReplyType { BT_FW_NO_REPLY, BT_FW_NONE, BT_FW_NEED, BT_FW_UPDATING, BT_FW_ACK, BT_FW_NAK, BT_FW_OK, BT_FW_FAIL };

static BtFwStep btFwStep = BT_FW_OFF;
static std::atomic<bool> btFwSending{false};  // UART を更新に使っている（BT_FW_BEGIN から BT_FW_VERIFY まで）
static bool btFwBootBt = false;  // Bluetooth 入力モードで起動して、モードのまま（更新の確認を先に行う）
static BtFwReplyType btFwReply = BT_FW_NO_REPLY;
static long btFwReplyValue = 0;
static char btFwReplyText[64];
static unsigned long btFwStepMs = 0;  // この段階に入った時刻
static unsigned long btFwSendMs = 0;  // 最後に送った時刻

static File btFwFile;
static String btFwPath;
static int btFwVersion = 0;      // ファイルのバージョン
static int btFwOldVersion = 0;   // 受信係のバージョン
static size_t btFwSize = 0;
static size_t btFwOffset = 0;    // 確認や送信が済んだバイト数
static char btFwMd5[33] = "";
static MD5Builder btFwHash;
static char btFwMarker[24];      // ファイルの中にあるはずの文字列（末尾の '\0' も含めて探す）
static size_t btFwMarkerLen = 0;
static size_t btFwMatched = 0;
static bool btFwMarkerFound = false;
static bool btFwHeaderOk = false;
static int btFwFails = 0;
static uint32_t btFwBaud = BT_FW_BASE_BAUD;
static uint16_t btFwSeq = 0;
static int btFwRetries = 0;
static bool btFwBlockSent = false;
static bool btFwReceiverOk = false;  // "FW OK" を受け取った
static uint8_t btFwFrame[2 + 4 + BT_FW_BLOCK_SIZE + 4];  // A5 5A、番号、長さ、データ、CRC32

// 送っている間は true。ボタンのタスクから呼べる
bool btFwBusy() { return btFwSending; }

// Bluetooth 入力モードで起動して、更新の確認や更新がまだ終わっていない。メインループから呼ぶ
static bool btFwHoldsBt() { return btFwBootBt && btFwStep != BT_FW_OFF; }

// ログを1行、シリアルと update.log に出す
static void btFwLog(const char* format, ...) {
  char message[160];
  va_list args;
  va_start(args, format);
  vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  Serial.printf("BT FW: %s\n", message);

  File f = FFat.open(BT_FW_LOG_FILE, "r");
  const size_t size = f ? f.size() : 0;
  if (f) f.close();
  if (size > BT_FW_LOG_MAX) {
    FFat.remove(BT_FW_OLD_LOG_FILE);
    FFat.rename(BT_FW_LOG_FILE, BT_FW_OLD_LOG_FILE);
  }
  f = FFat.open(BT_FW_LOG_FILE, "a");
  if (!f) {
    Serial.println("Failed to open " BT_FW_LOG_FILE);
    return;
  }
  char when[24] = "----/--/-- --:--:--";
  const time_t now = time(nullptr);
  if (bootLogTimeValid(now)) {
    struct tm t;
    localtime_r(&now, &t);
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &t);
  }
  f.printf("%s  %s\r\n", when, message);
  f.close();
}

// バージョンを "1.00" の形にする
static String btFwVersionText(int v) {
  char text[16];
  snprintf(text, sizeof(text), "%d.%02d", v / 100, v % 100);
  return String(text);
}

// "esp32fw_xxx.bin"（xxx は3桁の数字）ならバージョン、違えば -1
static int btFwNameVersion(const char* name) {
  if (strlen(name) != 15 || strncasecmp(name, "esp32fw_", 8) || strcasecmp(name + 11, ".bin")) return -1;
  for (int i = 8; i < 11; i++) {
    if (!isdigit((uint8_t)name[i])) return -1;
  }
  return atoi(name + 8);
}

// 一番大きいバージョンのファイルを探して、btFwPath と btFwVersion に入れる。無ければ false
static bool btFwFindFile() {
  File dir = FFat.open(BT_FW_DIR, "r");
  if (!dir || !dir.isDirectory()) return false;
  int best = -1;
  while (File entry = dir.openNextFile()) {
    const char* slash = strrchr(entry.name(), '/');
    const char* name = slash ? slash + 1 : entry.name();
    const int version = entry.isDirectory() ? -1 : btFwNameVersion(name);
    if (version > best) {
      best = version;
      btFwPath = String(BT_FW_DIR "/") + name;
    }
    entry.close();
  }
  dir.close();
  btFwVersion = best;
  return best >= 0;
}

// FATFSをマウントした後（Bluetooth 入力モードを復元した後）に呼ぶ。フォルダが無ければ作る
void btFwInit() {
  if ((!FFat.exists(BT_FW_PARENT_DIR) && !FFat.mkdir(BT_FW_PARENT_DIR)) ||
      (!FFat.exists(BT_FW_DIR) && !FFat.mkdir(BT_FW_DIR))) {
    Serial.println("Failed to create " BT_FW_DIR);
    return;
  }
  if (!btFwFindFile()) return;  // 更新するファイルが無ければ、何もしない（Bluetooth 入力モードも待たせない）
  btFwStep = BT_FW_WAIT;
  btFwBootBt = playerBtMode();
}

static int btFwLoadFails() {
  File f = FFat.open(BT_FW_STATE_FILE, "r");
  if (!f) return 0;
  const String line = f.readStringUntil('\n');
  f.close();
  char md5[33];
  int fails;
  if (sscanf(line.c_str(), "%32s %d", md5, &fails) != 2 || strcmp(md5, btFwMd5)) return 0;  // 別のファイルの記録
  return fails;
}

static void btFwSaveFails(int fails) {
  File f = FFat.open(BT_FW_STATE_FILE, "w");
  if (!f) {
    Serial.println("Failed to write " BT_FW_STATE_FILE);
    return;
  }
  f.printf("%s %d\r\n", btFwMd5, fails);
  f.close();
}

static void btFwEnter(BtFwStep step) {
  btFwStep = step;
  btFwSending = step >= BT_FW_BEGIN;
  btFwStepMs = millis();
  btFwSendMs = btFwStepMs;
  btFwReply = BT_FW_NO_REPLY;
}

static void btFwSetBaud(uint32_t baud) {
  Serial1.flush();
  Serial1.updateBaudRate(baud);
}

// 番号と長さとデータを入れた btFwFrame を送る
static void btFwSendFrame(uint16_t seq, uint16_t len) {
  btFwFrame[0] = 0xA5;
  btFwFrame[1] = 0x5A;
  btFwFrame[2] = seq & 0xFF;
  btFwFrame[3] = seq >> 8;
  btFwFrame[4] = len & 0xFF;
  btFwFrame[5] = len >> 8;
  const uint32_t crc = esp_rom_crc32_le(0, btFwFrame + 2, 4 + len);
  memcpy(btFwFrame + 6 + len, &crc, 4);
  Serial1.write(btFwFrame, 6 + len + 4);
}

static void btFwFinish() {
  if (btFwFile) btFwFile.close();
  btFwEnter(BT_FW_OFF);
}

// 失敗。block なら、このファイルではもう更新しない
static void btFwFail(const char* reason, bool block = false) {
  if (btFwSending) {
    if (btFwStep < BT_FW_VERIFY) btFwSendFrame(0, 0);  // 受信係がまだ待っていれば、中止させる
    btFwSetBaud(BT_FW_BASE_BAUD);
  }
  btFwFails = block ? BT_FW_MAX_FAILS : btFwFails + 1;
  btFwSaveFails(btFwFails);
  btFwLog("FAILED %s -> %s (%s, %u bytes): %s [%d/%d]", btFwVersionText(btFwOldVersion).c_str(),
          btFwVersionText(btFwVersion).c_str(), btFwPath.c_str() + strlen(BT_FW_DIR "/"), (unsigned)btFwSize, reason,
          btFwFails, BT_FW_MAX_FAILS);
  if (btFwFails >= BT_FW_MAX_FAILS) btFwLog("This file will not be tried again. Replace it, or delete update.state");
  displayShowFwResult(false);
  btFwFinish();
}

// スリープの前に呼ぶ：更新中なら中止する（失敗の回数には数えない）
void btFwAbortForSleep() {
  if (!btFwSending) return;
  if (btFwStep < BT_FW_VERIFY) {
    btFwSendFrame(0, 0);
    btFwLog("ABORTED %s -> %s at %u%%: the player is going to sleep (will retry)", btFwVersionText(btFwOldVersion).c_str(),
            btFwVersionText(btFwVersion).c_str(), (unsigned)(btFwOffset * 100 / btFwSize));
  } else {
    btFwLog("NOT VERIFIED %s: the player is going to sleep", btFwVersionText(btFwVersion).c_str());
  }
  btFwSetBaud(BT_FW_BASE_BAUD);
  btFwFinish();
}

// 受信係からの "FW " より後ろを受け取る
void btFwLine(const char* text) {
  static const struct {
    const char* name;
    BtFwReplyType type;
  } replies[] = { { "NONE ", BT_FW_NONE }, { "NEED ", BT_FW_NEED }, { "UPDATING ", BT_FW_UPDATING }, { "ACK ", BT_FW_ACK },
                  { "NAK ", BT_FW_NAK },   { "OK ", BT_FW_OK },     { "FAIL ", BT_FW_FAIL } };
  if (btFwStep == BT_FW_OFF) return;
  for (const auto& r : replies) {
    const size_t n = strlen(r.name);
    if (strncmp(text, r.name, n)) continue;
    btFwReply = r.type;
    btFwReplyValue = atol(text + n);
    strlcpy(btFwReplyText, text + n, sizeof(btFwReplyText));
    return;
  }
}

static void btFwStartPrepare() {
  btFwFile = FFat.open(btFwPath, "r");
  btFwSize = btFwFile ? btFwFile.size() : 0;
  btFwOffset = 0;
  btFwMd5[0] = '\0';
  btFwMatched = 0;
  btFwMarkerFound = false;
  btFwHeaderOk = false;
  btFwMarkerLen = snprintf(btFwMarker, sizeof(btFwMarker), "STELLA-BTRX-FW:%03d", btFwVersion) + 1;
  btFwHash.begin();
  btFwEnter(BT_FW_PREPARE);
}

// ファイルを少しずつ読んで、MD5 の計算と中身の確認をする
static void btFwPreparePoll() {
  uint8_t* data = btFwFrame + 6;
  for (int i = 0; i < BT_FW_PREPARE_BLOCKS && btFwOffset < btFwSize; i++) {
    const size_t want = min(BT_FW_BLOCK_SIZE, btFwSize - btFwOffset);
    if (btFwFile.read(data, want) != want) {
      btFwLog("Cannot read %s", btFwPath.c_str());
      btFwFinish();
      return;
    }
    // ESP32 のアプリのイメージ：先頭が 0xE9 で、チップの番号が 0
    if (!btFwOffset) btFwHeaderOk = want >= 24 && data[0] == 0xE9 && data[12] == 0 && data[13] == 0;
    btFwHash.add(data, want);
    for (size_t n = 0; n < want && !btFwMarkerFound; n++) {
      if (data[n] == (uint8_t)btFwMarker[btFwMatched]) btFwMatched++;
      else btFwMatched = data[n] == (uint8_t)btFwMarker[0] ? 1 : 0;
      btFwMarkerFound = btFwMatched == btFwMarkerLen;
    }
    btFwOffset += want;
  }
  if (btFwOffset < btFwSize) return;

  btFwHash.calculate();
  btFwHash.getChars(btFwMd5);
  btFwFails = btFwLoadFails();
  if (btFwFails >= BT_FW_MAX_FAILS) {
    Serial.printf("BT FW: %s skipped (failed before. see " BT_FW_LOG_FILE ")\n", btFwPath.c_str());
    btFwFinish();
  } else if (btFwSize < BT_FW_MIN_SIZE || btFwSize > BT_FW_MAX_SIZE) {
    btFwFail("invalid file size", true);
  } else if (!btFwHeaderOk) {
    btFwFail("not an ESP32 application image (use Project10.ino.bin)", true);
  } else if (!btFwMarkerFound) {
    btFwFail("the file does not contain receiver firmware of the version in its name", true);
  } else {
    btFwBaud = btFwFails ? BT_FW_BASE_BAUD : BT_FW_FAST_BAUD;
    btFwReceiverOk = false;
    btFwOffset = 0;  // ここからは、送ったバイト数
    btFwEnter(BT_FW_BEGIN);
    btFwSendMs -= BT_FW_REQUEST_MS;  // すぐに送る
    displayShowFwProgress(0);
    btFwLog("START %s -> %s (%u bytes, %lu bps)", btFwVersionText(btFwOldVersion).c_str(),
            btFwVersionText(btFwVersion).c_str(), (unsigned)btFwSize, (unsigned long)btFwBaud);
  }
}

// ブロックを送り、返事で次に進む
static void btFwDataPoll(BtFwReplyType reply) {
  const size_t len = min(BT_FW_BLOCK_SIZE, btFwSize - btFwOffset);
  const bool answered = reply == BT_FW_ACK || reply == BT_FW_NAK;
  if (reply == BT_FW_OK && btFwOffset + len >= btFwSize) {  // 最後の "FW ACK" を取りこぼした
    btFwReceiverOk = true;
    btFwEnter(BT_FW_VERIFY);
    btFwSetBaud(BT_FW_BASE_BAUD);
    return;
  }
  if (answered && btFwReplyValue == (uint16_t)(btFwSeq + 1)) {  // 書き込まれた
    btFwOffset += len;
    btFwSeq++;
    btFwRetries = 0;
    btFwBlockSent = false;
    displayShowFwProgress(btFwOffset * 100 / btFwSize);
    if (btFwOffset >= btFwSize) {
      btFwEnter(BT_FW_RESULT);
      return;
    }
  } else if (btFwBlockSent && ((reply == BT_FW_NAK && btFwReplyValue == btFwSeq) ||
                               millis() - btFwSendMs >= BT_FW_ACK_TIMEOUT_MS)) {
    btFwBlockSent = false;
    if (++btFwRetries > BT_FW_BLOCK_RETRIES) {
      char reason[48];
      snprintf(reason, sizeof(reason), "no ACK for block %u (%u%%)", (unsigned)btFwSeq,
               (unsigned)(btFwOffset * 100 / btFwSize));
      btFwFail(reason);
      return;
    }
  }
  if (btFwBlockSent) return;
  const size_t next = min(BT_FW_BLOCK_SIZE, btFwSize - btFwOffset);
  if (!btFwFile.seek(btFwOffset) || btFwFile.read(btFwFrame + 6, next) != next) {
    btFwFail("cannot read the file");
    return;
  }
  btFwSendFrame(btFwSeq, next);
  btFwBlockSent = true;
  btFwSendMs = millis();
}

// メインループから呼ぶ。receiverFound：受信係を確認できた、btWanted：Bluetooth 入力モード（に入ろうとしている）。
// 戻り値が true の間は UART を更新に使っているので、ほかのコマンドを送らないこと
static bool btFwPoll(bool receiverFound, bool btWanted) {
  if (btFwStep == BT_FW_OFF) return false;
  if (!btWanted) btFwBootBt = false;  // モードを抜けた（受信係が見つからない場合を含む）
  if (btFwStep < BT_FW_BEGIN && btWanted && !btFwBootBt) {  // 後からモードに入ったときは、音を優先する
    Serial.println("BT FW: update check skipped (Bluetooth input)");
    btFwFinish();
    return false;
  }
  const BtFwReplyType reply = btFwReply;
  btFwReply = BT_FW_NO_REPLY;
  const unsigned long now = millis();
  const unsigned long elapsed = now - btFwStepMs;
  if (reply == BT_FW_FAIL && btFwStep >= BT_FW_BEGIN && btFwStep < BT_FW_VERIFY) {
    char reason[80];
    snprintf(reason, sizeof(reason), "receiver: %s", btFwReplyText);
    btFwFail(reason);
    return false;
  }

  switch (btFwStep) {
    case BT_FW_WAIT:
      if (!receiverFound) break;
      if (btFwFindFile()) btFwEnter(BT_FW_CHECK);
      else btFwFinish();
      break;

    case BT_FW_CHECK:
      if (reply == BT_FW_NONE) {
        Serial.printf("BT FW: no update (receiver %s)\n", btFwVersionText(btFwReplyValue).c_str());
        btFwFinish();
      } else if (reply == BT_FW_NEED && btFwReplyValue > btFwVersion) {
        Serial.printf("BT FW: no update (the file %s is older than the receiver %s)\n",
                      btFwVersionText(btFwVersion).c_str(), btFwVersionText(btFwReplyValue).c_str());
        btFwFinish();
      } else if (reply == BT_FW_NEED) {
        btFwOldVersion = btFwReplyValue;
        btFwStartPrepare();
      } else if (elapsed >= BT_FW_CHECK_TIMEOUT_MS) {
        Serial.println("BT FW: no reply (the receiver does not support updates)");
        btFwFinish();
      } else if (now - btFwSendMs >= BT_FW_REQUEST_MS) {
        btFwSendMs = now;
        Serial1.printf("\nFW CHECK %d\n", btFwVersion);
      }
      break;

    case BT_FW_PREPARE:
      btFwPreparePoll();
      break;

    case BT_FW_BEGIN:
      if (reply == BT_FW_UPDATING && btFwReplyValue == (long)btFwBaud) {
        btFwSetBaud(btFwBaud);
        btFwOffset = 0;
        btFwSeq = 0;
        btFwRetries = 0;
        btFwBlockSent = false;
        btFwEnter(BT_FW_DATA);
      } else if (reply == BT_FW_NONE) {
        btFwFail("receiver says no update is needed");
      } else if (elapsed >= BT_FW_BEGIN_TIMEOUT_MS) {
        btFwFail("no reply to FW BEGIN");
      } else if (now - btFwSendMs >= BT_FW_REQUEST_MS) {
        btFwSendMs = now;
        Serial1.printf("\nFW BEGIN %u %s %d %lu\n", (unsigned)btFwSize, btFwMd5, btFwVersion, (unsigned long)btFwBaud);
      }
      break;

    case BT_FW_DATA:
      btFwDataPoll(reply);
      break;

    case BT_FW_RESULT:
      if (reply == BT_FW_OK || elapsed >= BT_FW_RESULT_TIMEOUT_MS) {  // 返事が無くても、バージョンで確かめる
        btFwReceiverOk = reply == BT_FW_OK;
        btFwEnter(BT_FW_VERIFY);
        btFwSetBaud(BT_FW_BASE_BAUD);
      }
      break;

    case BT_FW_VERIFY:
      if (elapsed < BT_FW_REBOOT_MS) break;  // 再起動する前の返事は使わない
      if (reply == BT_FW_NONE && btFwReplyValue == btFwVersion) {
        btFwLog("SUCCESS %s -> %s", btFwVersionText(btFwOldVersion).c_str(), btFwVersionText(btFwVersion).c_str());
        FFat.remove(BT_FW_STATE_FILE);
        displayShowFwResult(true);
        btFwFinish();
      } else if (reply == BT_FW_NEED) {
        char reason[64];
        snprintf(reason, sizeof(reason), "after restart the receiver is %s", btFwVersionText(btFwReplyValue).c_str());
        btFwFail(reason, btFwReceiverOk);  // 書き込めたのにバージョンが違うなら、くり返さない
      } else if (elapsed >= BT_FW_VERIFY_TIMEOUT_MS) {
        btFwFail("no reply after restart");
      } else if (now - btFwSendMs >= BT_FW_REQUEST_MS) {
        btFwSendMs = now;
        Serial1.printf("\nFW CHECK %d\n", btFwVersion);
      }
      break;

    default:
      break;
  }
  return btFwSending;
}

#endif  // BT_FIRMWARE_H
