// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef FW_UPDATE_H
#define FW_UPDATE_H

// 本体から UART でファームウェアを受け取って、自分を更新する（本体側は Project9/BtFirmware.h）。
// 通信（行は Project9/BtVolume.h と同じテキスト。バージョンは3桁の整数で、100 が 1.00）：
//   本体 → 受信係  "FW CHECK v"                  持っているファームが v。起きているときも待機中も、すぐに返事をする
//                  "FW BEGIN size md5 v baud"   更新を始める。起きているときは待機に入り（スマートフォンを切断して再起動）、
//                                                待機中に届いた分で更新を始める（本体は返事があるまで送り直す）
//   受信係 → 本体  "FW NONE v"      更新なし（v は受信係のバージョン。"FW CHECK" の値と同じ）
//                  "FW NEED v"      バージョンが違う（v は受信係のバージョン。本体は、自分のファイルが新しいときだけ更新する）
//                  "FW UPDATING b"  更新中。この行を送った後、通信速度を b にして、データを待つ
//                  "FW ACK n"       ブロックを書き込んだ。n は次に欲しいブロックの番号
//                  "FW NAK n"       受け取ったブロックが壊れていた。n を送り直してほしい
//                  "FW OK v"        書き込みと検証に成功した。v に切り替えるために再起動する（3回続けて送る）
//                  "FW FAIL 理由"   更新に失敗した。前のプログラムのまま再起動する（3回続けて送る）
// データのブロック（本体 → 受信係、バイナリ。数値は下位バイトが先）：
//   A5 5A | 番号(2) | 長さ(2) | データ（1024 バイト。最後だけ短い） | CRC32(4。番号からデータの末尾まで)
//   長さ 0 のブロックは、中止の指示。
// 書き込み先は、使っていないほうのアプリ領域（OTA）。全体の MD5 とイメージの検証に成功したときだけ起動先を切り替えるので、
// 途中で電源が切れても、失敗しても、前のプログラムで起動する。
// 更新した直後の最初の起動（確定前）では、確定の前に自己診断をする（Project10.ino の setup）：
//   I2S と Bluetooth を普通に起動し、Bluetooth が動き出したら確定して、待機に入る（スマートフォンへは接続しない）。
//   I2S か Bluetooth の起動に失敗したら、すぐに前のプログラムに戻す。起動の途中で止まったときは、
//   FW_VERIFY_WATCHDOG_MS（20秒）で再起動する。確定する前に再起動（例外・ウォッチドッグを含む）すると、
//   ブートローダーが前のプログラムに戻す（ロールバック。CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE）。
// 本体（BtFirmware.h）は、"FW OK" の後、2秒待ってから最長30秒、"FW CHECK" で新しいバージョンになったかを確かめる。
// 20秒で戻る場合も、前のプログラムの起動の時間を入れて、その中に収まる。
// パーティションは、OTA できる構成（PartitionScheme=min_spiffs）が必要。
// 更新中は、状態表示の LED を点滅させ、起動状態の LED を点灯する（再起動するまで）。
// Project10.ino の中（FW_VERSION、LED_PIN、POWER_LED_PIN、ledsBegin、ledSet、LOGT、restartToStandby の定義の後）で読み込む。

#include <Ticker.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>

static_assert(FW_VERSION >= 100 && FW_VERSION <= 999, "FW_VERSION は3桁の整数（100 = 1.00）");

#define FW_STRINGIFY2(x) #x
#define FW_STRINGIFY(x) FW_STRINGIFY2(x)
// 本体は、.bin の中のこの文字列で、受信係のファームであることと、ファイル名のとおりのバージョンであることを確かめる
static const char FW_MARKER[] = "STELLA-BTRX-FW:" FW_STRINGIFY(FW_VERSION);

const uint32_t FW_BASE_BAUD = 115200;          // 通常の通信速度
const uint32_t FW_FAST_BAUD = 460800;          // 転送中に使える通信速度
const size_t FW_BLOCK_SIZE = 1024;             // 1ブロックのデータの最大（本体の BT_FW_BLOCK_SIZE と合わせる）
const size_t FW_LINE_SIZE = 96;                // 本体から受け取る行の最大（一番長いのは "FW BEGIN"）
const size_t FW_RX_BUFFER = 2048;              // 受信バッファ（1ブロックが入る大きさ）
const uint32_t FW_BLOCK_TIMEOUT_MS = 10000;    // この時間、次のブロックを正しく受け取れなければ、失敗
const uint32_t FW_BYTE_TIMEOUT_MS = 500;       // ブロックの途中で、続きを待つ時間
const int FW_REPLY_REPEAT = 3;                 // 結果を続けて送る回数
const uint32_t FW_LED_BLINK_MS = 250;          // 更新中に LED の点灯と消灯を切り替える間隔
const uint32_t FW_VERIFY_WATCHDOG_MS = 20000;  // 更新直後の起動で、確定できないまま過ぎたら再起動（前のプログラムに戻る）する時間

// 新しいプログラムが起動できたことを確認するまで、ロールバックの対象にしておく（コアの自動の確定を止める）
extern "C" bool verifyRollbackLater() { return true; }

// 更新した直後の最初の起動で、まだ確定していないか（USB で書き込んだプログラムは、false）
bool fwPendingVerify() {
  esp_ota_img_states_t state;
  if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK) return false;
  return state == ESP_OTA_IMG_PENDING_VERIFY;
}

static esp_timer_handle_t fwVerifyTimer = nullptr;

// 確定の前に動き出さなくなったときのための見張り（タイマーのタスクで動くので、loop が止まっていても働く）。
// 時間が来たら再起動する。確定前の再起動なので、ブートローダーが前のプログラムに戻す
void fwVerifyWatchdogStart() {
  esp_timer_create_args_t args = {};
  args.callback = [](void*) {
    esp_rom_printf("FW: self-check timeout, restarting (rollback)\n");
    esp_restart();
  };
  args.name = "fwVerify";
  if (esp_timer_create(&args, &fwVerifyTimer) != ESP_OK) return;
  esp_timer_start_once(fwVerifyTimer, (uint64_t)FW_VERIFY_WATCHDOG_MS * 1000);
}

// 起動できたので、このプログラムを確定する（更新直後でなければ、何もしない）。再起動する処理より前に呼ぶ
void fwConfirmRunning() {
  if (!fwPendingVerify()) return;
  if (fwVerifyTimer) esp_timer_stop(fwVerifyTimer);
  esp_ota_mark_app_valid_cancel_rollback();
  LOGT("FW: new firmware confirmed");
}

// 起動に失敗した（戻らない）。更新直後なら、すぐに前のプログラムに戻す。そうでなければ止まる
void fwBootFailed() {
  if (fwPendingVerify()) {
    LOGT("FW: self-check failed, rolling back");
    Serial.flush();
    esp_ota_mark_app_invalid_rollback_and_reboot();  // 失敗したときだけ戻ってくる。そのときは見張りが再起動する
  }
  while (true) delay(1000);
}

// "FW CHECK v" への返事
void fwReplyCheck(const char* args) {
  Serial2.printf("\nFW %s %d\n", atoi(args) == FW_VERSION ? "NONE" : "NEED", FW_VERSION);
}

struct FwRequest {
  unsigned long size;
  char md5[33];
  int version;
  unsigned long baud;
};

// "FW BEGIN " より後ろを読む。形式が合わなければ false
bool fwParseBegin(const char* args, FwRequest& r) {
  int end = -1;
  if (sscanf(args, "%lu %32[0-9a-f] %d %lu%n", &r.size, r.md5, &r.version, &r.baud, &end) != 4) return false;
  return end >= 0 && !args[end] && strlen(r.md5) == 32 && (r.baud == FW_BASE_BAUD || r.baud == FW_FAST_BAUD);
}

// 失敗を本体に知らせて、待機に戻る（戻らない）
static void fwFail(const char* reason) {
  LOGT("FW: failed: %s", reason);
  Update.abort();
  for (int i = 0; i < FW_REPLY_REPEAT; i++) {
    Serial2.printf("\nFW FAIL %s\n", reason);
    Serial2.flush();
    delay(20);
  }
  restartToStandby();
}

// n バイトを受け取る。途中で FW_BYTE_TIMEOUT_MS 届かなければ false
static bool fwReadExact(uint8_t* dst, size_t n) {
  size_t done = 0;
  uint32_t lastMs = millis();
  while (done < n) {
    const int available = Serial2.available();
    if (available > 0) {
      done += Serial2.read(dst + done, min((size_t)available, n - done));
      lastMs = millis();
    } else if (millis() - lastMs >= FW_BYTE_TIMEOUT_MS) {
      return false;
    } else {
      delay(1);
    }
  }
  return true;
}

// 1ブロックを受け取る。frame には番号から CRC までが入る。
// 戻り値：1 受け取った、0 ブロックの始まりが無い、-1 壊れている
static int fwReadFrame(uint8_t* frame, uint16_t& seq, uint16_t& len) {
  const uint32_t startMs = millis();
  int previous = -1;
  while (true) {  // 始まり（A5 5A）を探す。ほかのバイトは捨てる
    const int ch = Serial2.read();
    if (ch >= 0) {
      if (previous == 0xA5 && ch == 0x5A) break;
      previous = ch;
    } else {
      delay(1);
    }
    if (millis() - startMs >= FW_BYTE_TIMEOUT_MS) return 0;
  }
  if (!fwReadExact(frame, 4)) return -1;
  seq = frame[0] | (frame[1] << 8);
  len = frame[2] | (frame[3] << 8);
  if (len > FW_BLOCK_SIZE || !fwReadExact(frame + 4, len + 4)) return -1;
  uint32_t crc;
  memcpy(&crc, frame + 4 + len, 4);
  return crc == esp_rom_crc32_le(0, frame, 4 + len) ? 1 : -1;
}

// 受信が途切れるまで読み捨てる
static void fwDrain() {
  const uint32_t startMs = millis();
  uint32_t lastMs = startMs;
  while (millis() - lastMs < 20 && millis() - startMs < 500) {
    if (Serial2.read() >= 0) lastMs = millis();
    else delay(1);
  }
}

// 更新中の点滅。受信や書き込みで処理が止まっていても続くように、タイマーで切り替える
static Ticker fwLedTicker;

static void fwStartBlink() {
  ledSet(LED_PIN, true);
  fwLedTicker.attach_ms(FW_LED_BLINK_MS, []() {
    static bool on = true;
    on = !on;
    ledSet(LED_PIN, on);
  });
}

// 待機中に "FW BEGIN" を受け取った。更新を始めたら、成功でも失敗でも再起動するので、戻らない。
// 指示の形式が合わないときや、同じバージョンのときは、何もせずに戻る
void fwRunUpdate(const char* args) {
  FwRequest r;
  if (!fwParseBegin(args, r)) return;
  if (r.version == FW_VERSION) {
    Serial2.printf("\nFW NONE %d\n", FW_VERSION);
    return;
  }
  LOGT("FW: update %d -> %d (%lu bytes, %lu bps)", FW_VERSION, r.version, r.size, r.baud);
  ledsBegin();
  ledSet(POWER_LED_PIN, true);  // 待機中に始まるが、更新中は起きている
  fwStartBlink();
  if (!Update.begin(r.size)) fwFail(Update.errorString());
  if (!Update.setMD5(r.md5)) fwFail("bad MD5");

  Serial2.printf("\nFW UPDATING %lu\n", r.baud);
  Serial2.flush();
  if (r.baud != FW_BASE_BAUD) Serial2.updateBaudRate(r.baud);

  static uint8_t frame[4 + FW_BLOCK_SIZE + 4];
  size_t written = 0;
  uint16_t expected = 0;
  uint32_t blockMs = millis();
  while (written < r.size) {
    if (millis() - blockMs >= FW_BLOCK_TIMEOUT_MS) fwFail("data timeout");
    uint16_t seq, len;
    const int result = fwReadFrame(frame, seq, len);
    if (result == 0) continue;
    if (result < 0) {
      fwDrain();
      Serial2.printf("\nFW NAK %u\n", (unsigned)expected);
      continue;
    }
    if (len == 0) fwFail("aborted by player");
    if (seq == expected) {
      if (len != min(FW_BLOCK_SIZE, (size_t)r.size - written)) fwFail("wrong block size");
      if (Update.write(frame + 4, len) != len) fwFail(Update.errorString());
      written += len;
      expected++;
      blockMs = millis();
    }
    Serial2.printf("\nFW ACK %u\n", (unsigned)expected);  // 同じブロックがもう一度届いた場合も、返事をする
  }

  if (!Update.end()) fwFail(Update.errorString());  // MD5 とイメージを検証して、起動先を切り替える
  LOGT("FW: success, restarting");
  for (int i = 0; i < FW_REPLY_REPEAT; i++) {
    Serial2.printf("\nFW OK %d\n", r.version);
    Serial2.flush();
    delay(20);
  }
  restartToStandby();
}

#endif  // FW_UPDATE_H
