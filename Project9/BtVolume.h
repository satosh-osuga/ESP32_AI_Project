// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BT_VOLUME_H
#define BT_VOLUME_H

// Bluetooth 入力モードの音量を、スマートフォンと連動させる。受信係のESP32（Project10）と UART でやり取りする。
// 受信係を使うのは Bluetooth 入力モードの間だけ。モードを抜けたら "IDLE" を送る。受信係は、スマートフォンが
// 再生中なら一時停止させて、しばらく（3分。Project10 の HOLD_MS）接続を維持し、その間にモードに戻れば再生を再開する。
// 時間が過ぎたら待機する（受信係は Bluetooth を止める。スマートフォンは切断される）。
// 本体がスリープするときは "SLEEP" を送り、すぐに待機させる。
// 音量を実際にかけるのは本体だけ（受信係は、本体が "BT" を送っている間は音声を減衰しない）。
// 1行1件のテキストで、形式の合わない行は無視する（GPIO43 には、起動時に ROM のメッセージが出る）。
//   受信係 → 本体  "LINK c v"  1秒ごとと変化時。c: スマートフォン接続中なら 1、v: スマートフォンの音量（0-127、不明は -1）
//                  "CPU a b"   約1秒ごと（起きている間）。受信係の CPU0 と CPU1 の負荷（0-100%）。診断に表示する（Diag.h）
//                  "REG"       スマートフォンが、音量の通知を受け付けるようになった
//                  "VOL v"     スマートフォンで音量が変えられた
//                  "META 曲名<TAB>アーティスト名"
//                              スマートフォンで再生中の曲（UTF-8。制御文字は含まない。曲名は120バイト、
//                              アーティスト名は80バイトまで。不明な項目は空）。本体が "BT" を送っている間、
//                              変化時と、"BT" が届き始めたときと、5秒ごと
//                  "PONG"      "PING" への返事（待機中も返す）
//                  "FW NONE v" "FW NEED v"
//                              "FW CHECK" への返事。バージョンが同じ/違う（v は受信係のファームのバージョン。100 が 1.00）。
//                              本体が更新するのは、違っていて、本体のファイルのほうが新しいときだけ
//                  "FW UPDATING b"  更新中。このあと通信速度を b にする
//                  "FW ACK n" "FW NAK n"  次に欲しいブロックの番号 / 壊れていたので n を送り直してほしい
//                  "FW OK v"   更新に成功した（再起動する）
//                  "FW FAIL 理由"  更新に失敗した（前のプログラムのまま再起動する）
//   本体 → 受信係  "PING"      受信係があるかの確認。起動してから最長10秒と、Bluetooth 入力モードに入る前の確認中に、
//                              0.5秒ごと。待機中の受信係は、返事をして待機を続ける
//                  "BT"        Bluetooth 入力モード中、1秒ごと
//                  "VOL v"     本体の音量（スマートフォンを合わせる）
//                  "PREV" "NEXT"  Bluetooth 入力モード中の前/次フォルダースイッチ（スマートフォンを前の曲/次の曲にする）
//                  "WAKE"      Bluetooth 入力モードに入ったときと、モード中は1秒ごと（受信係から届くまでは
//                              0.2秒ごと）。待機中の受信係を起こす（取りこぼしても次で起きる）。
//                              接続を維持している受信係は、モードに戻ったとみなす
//                  "IDLE"      モードを抜けたとき（起動時を含む。3回続けて送る）。モード外で "LINK" が届いたら
//                              （受信係が起きている）、もう一度送る（1回）。受信係は、スマートフォンが接続していれば
//                              接続を維持し（何度届いても、維持の時間は延びない）、接続していなければ待機する
//                  "SLEEP"     受信係をすぐに待機させる（3回続けて送る）。本体がスリープに入る直前
//                  "FW CHECK v"  本体にあるファームのバージョン。起動時、受信係を確認した後で（返事があるまで0.5秒ごと）
//                  "FW BEGIN size md5 v baud"  更新を始める（返事があるまで0.5秒ごと）
// 受信係のファーム更新（BtFirmware.h、Project10/FwUpdate.h）："FW UPDATING" の後は、ファームの内容をバイナリのブロックで
// 送る（1ブロックごとに "FW ACK" を待つ）。更新で UART を使っている間は、上のほかのコマンドは送らない。
// 待機中の受信係は "PONG" のほかは何も送らず、本体から何か届くたびに起きて "WAKE" を待つので、
// 受信係の確認が終われば、モード外では "LINK" が届かない限り何も送らない。
//
// 受信係の確認：受信係から一度も届いていなければ、Bluetooth 入力モードに入らない。
//   ・起動してから最長10秒、"PING" を送る。形式の合う行が一度でも届けば「受信係あり」と覚える（電源を切るかスリープするまで）
//   ・まだ届いていないときに再生/一時停止スイッチを長押しすると、もう一度確認し（最長3秒。起動の確認中なら、その終わりまで）、
//     届けばモードに入る。届かなければ、画面に "No BT receiver" を出す
//   ・Bluetooth 入力モードで起動して（スリープからの復帰、または前回のモードを覚えていた電源の入れ直しやリセット）、
//     起動の確認の間に届かなければ、通常のモードに戻して同じ表示をする。覚えた内容は変えない（次の起動でまた試す）
// Bluetooth 入力モードで起動して、受信係のファームの置き場にファイルがあれば、受信係を確認した後、先に更新の確認
// （と更新）を行う。終わるまでは "WAKE" や "BT" を送らず、終わったら結果に関係なく通常の Bluetooth 入力モードの動作をする。
// スマートフォンの接続待ちの打ち切り：Bluetooth 入力モードで、スマートフォンが接続していない状態（"LINK" の c が 0、
// または受信係から届かない）が60秒（BT_NO_PHONE_MS）続いたら、モードを抜けて、画面に "No phone connected" を出す。
// モードに入ってからの接続待ちも、使用中に切断された後も同じ。接続したら、数え直す（接続中の再生停止では抜けない）。
// 抜けるときの動きは、長押しと同じ（受信係には "IDLE" を送るので、受信係は待機する）。
// 受信係を後から起動した場合や、"IDLE" を取りこぼした場合も、"LINK" への返事で本体のモードに合う。
// 接続したときとモードに入ったときは、本体とスマートフォンの小さいほうの音量に合わせる（急に大きな音が出ないように）。
// 未配線なら何も受信しないので、音量の連動はしない（"WAKE"、モードを抜けるときの "IDLE"、スリープ前の "SLEEP" は、受信を待たずに送る）。
// 受け取った曲の情報（Player.h に置き、本体の画面と Web 画面に出す）は、スマートフォンが切断されたとき、
// 受信係から届かなくなったとき、モードを出入りしたときに消す。
// メインループから呼ぶ（Display.h の後に include する）。

#include <driver/gpio.h>
#include <atomic>
#include "config.h"
#include "Player.h"
#include "Display.h"
#include "BtFirmware.h"

// 配線（各線に直列 1kΩ、GND は共通）。変える場合は config.h に同じ名前で #define する
#ifndef BT_UART_RX_PIN
#define BT_UART_RX_PIN 3   // ESP32 の GPIO17（TX）
#endif
#ifndef BT_UART_TX_PIN
#define BT_UART_TX_PIN 43  // ESP32 の GPIO16（RX）。U0TXD だが、シリアルは USB（CDCOnBoot=cdc）なので使える
#endif

static const uint32_t BT_UART_BAUD = 115200;
static const size_t BT_UART_RX_BUFFER = 1024;     // 受信バッファ。メインループが少し止まっても、"META" の行があふれないようにする
static const size_t BT_UART_TX_BUFFER = 2048;     // 送信バッファ。ファーム更新の1ブロックを、待たずに書けるようにする
static const size_t BT_LINE_SIZE = 256;           // 受信する1行の最大（一番長いのは "META"）
static const uint32_t BT_PING_MS = 500;           // "PING" を送る間隔
static const uint32_t BT_PROBE_BOOT_MS = 10000;   // 起動してから、受信係を確認する時間
static const uint32_t BT_PROBE_RETRY_MS = 3000;   // 長押しされたときに、確認し直す時間
static const uint32_t BT_LINK_TIMEOUT_MS = 3500;  // この時間受信が無ければ、受信係はつながっていない
static const uint32_t BT_NO_PHONE_MS = 60000;     // スマートフォンが接続していない状態がこの時間続いたら、モードを抜ける
static const uint32_t BT_BEAT_MS = 1000;          // "BT" を送る間隔
static const uint32_t BT_WAKE_MS = 1000;          // "WAKE" を送る間隔（受信係が待つ時間 2.5 秒より短くする）
static const uint32_t BT_WAKE_FAST_MS = 200;      // 同上。受信係から届くまで（起きるきっかけの1回目は読めないので、すぐに次を送る）
static const int BT_COMMAND_REPEAT = 3;           // "IDLE" "SLEEP" を続けて送る回数
static const uint32_t BT_IDLE_RETRY_MS = 500;     // モード外で "LINK" が届いたときに、"IDLE" を送り直す最短の間隔
static const uint32_t BT_VOL_SEND_MS = 100;       // 音量を送る最短の間隔（Web のスライダーなど、続けて変わるとき）
static const uint32_t BT_SETTLE_MS = 5000;        // 合わせた直後は、スマートフォンから大きい音量が届いても採用しない
static const uint32_t BT_ECHO_MS = 1000;          // 送ってからこの時間内に届く近い値は、送った値の折り返しとみなす
static const int BT_ECHO_RANGE = 5;               // 折り返しとみなす差（スマートフォン側の段階に丸められる分）

static bool btVolHeard = false;           // 受信係から一度でも受信した
static unsigned long btVolHeardMs = 0;
static bool btVolLinkReceived = false;    // "LINK" を受信した（受信係が起きている）。btPowerPoll が下ろす
static bool btVolPhone = false;           // スマートフォンが接続している
static int btVolPhoneValue = -1;          // スマートフォンの音量（0-127、不明は -1）
static bool btVolSynced = false;          // 音量を合わせた後（連動している）
static int btVolLast = 0;                 // 連動している本体の音量（0-100）。違っていれば、本体で変えられた
static int btVolSent = -1;                // 最後に送った値（0-127）
static unsigned long btVolSentMs = 0;
static unsigned long btVolSettleMs = 0;
static std::atomic<int> btSkipRequest{0};  // 曲送りの依頼（-1: 前の曲、+1: 次の曲、0: なし）
static std::atomic<bool> btReceiverFound{false};  // 受信係から一度でも届いた（受信係あり）
static std::atomic<bool> btEnterRequest{false};   // 受信係を確認できたら、Bluetooth 入力モードに入る

// 曲送りを依頼する。ボタンのタスクから呼べる（Serial1 への送信は、メインループの btVolumePoll が行う）
void btRequestSkip(int step) { btSkipRequest = step; }

// Bluetooth 入力モードの切り替え。ボタンのタスクから呼ぶ。受信係をまだ確認できていなければ、
// 確認を依頼する（確認とモードの切り替えは、メインループの btProbePoll が行う）
void btToggleInput() {
  if (!playerBtMode() && btFwBusy()) {  // 画面には、更新中の表示が出ている
    Serial.println("SW: Bluetooth input ignored (updating receiver)");
    return;
  }
  if (playerBtMode() || btReceiverFound) {
    playerToggleBt();
    Serial.println(playerBtMode() ? "SW: Bluetooth input on" : "SW: Bluetooth input off");
  } else {
    btEnterRequest = true;
    Serial.println("SW: Bluetooth input (check receiver)");
  }
}

// 音量の変換（本体 0-100、スマートフォン 0-127）。四捨五入なので、本体 → スマートフォン → 本体で値は変わらない
static int btVolToPhone(int v) { return (v * 127 + 50) / 100; }
static int btVolToBody(int v) { return (v * 100 + 63) / 127; }

// 本体の音量をスマートフォンに送る
static void btVolSend() {
  btVolLast = playerVolume;
  btVolSent = btVolToPhone(btVolLast);
  btVolSentMs = millis();
  Serial1.printf("VOL %d\n", btVolSent);
  Serial.printf("BT volume: send %d (%d/127)\n", btVolLast, btVolSent);
}

// スマートフォンで音量が変えられた
static void btVolFromPhone(int v) {
  if (!btVolSynced || !playerBtMode()) return;
  if (millis() - btVolSentMs < BT_ECHO_MS && abs(v - btVolSent) <= BT_ECHO_RANGE) return;
  const int body = btVolToBody(v);
  if (millis() - btVolSettleMs < BT_SETTLE_MS && body > (int)playerVolume) {  // 接続直後：本体の音量に下げてもらう
    btVolSend();
    return;
  }
  if (body == (int)playerVolume) return;
  displayAdjustActivity();
  playerSetVolume(body);
  btVolLast = playerVolume;  // 受けた値は送り返さない
  Serial.printf("BT volume: phone %d/127 -> %d\n", v, body);
}

// "META " より後ろ（曲名<TAB>アーティスト名）を保存する。区切りが無ければ false
static bool btMetaLine(const char* text) {
  const char* tab = strchr(text, '\t');
  if (!tab) return false;
  char title[BT_TITLE_MAX + 1];
  strlcpy(title, text, min(sizeof(title), (size_t)(tab - text) + 1));
  playerSetBtTrack(title, tab + 1);
  return true;
}

// 受信した1行を処理する
static void btVolLine(const char* line) {
  if (!strncmp(line, "FW ", 3)) {  // ファーム更新の返事（待機中も返ってくる）
    btFwLine(line + 3);
    return;
  }
  if (!strcmp(line, "PONG")) {  // 待機中も返ってくるので、つながっている（起きている）とはみなさない
    btReceiverFound = true;
    return;
  }
  int c, v, end = -1;
  if (sscanf(line, "LINK %d %d%n", &c, &v, &end) == 2 && end >= 0 && !line[end] && (c == 0 || c == 1) && v >= -1 && v <= 127) {
    btVolPhone = c == 1;
    btVolPhoneValue = v;
    btVolLinkReceived = true;
    if (!btVolPhone) playerSetBtTrack("", "");
  } else if (!strncmp(line, "META ", 5) && btMetaLine(line + 5)) {
    // 保存は btMetaLine で済んでいる
  } else if (end = -1, sscanf(line, "VOL %d%n", &v, &end) == 1 && end >= 0 && !line[end] && v >= 0 && v <= 127) {
    btVolPhoneValue = v;
    btVolFromPhone(v);
  } else if (end = -1, sscanf(line, "CPU %d %d%n", &c, &v, &end) == 2 && end >= 0 && !line[end] && c >= 0 && c <= 100 && v >= 0 && v <= 100) {
    diagBtCpu[0] = c;
    diagBtCpu[1] = v;
    diagBtCpuMs = millis();
    return;  // 届いたことにはしない（"LINK" より先に "BT" を送ると、音量を合わせる前に受信係が減衰をやめる）
  } else if (!strcmp(line, "REG")) {
    btVolSettleMs = millis();  // このあと、スマートフォンが接続時の音量を送ってくる
  } else {
    return;
  }
  btReceiverFound = true;
  btVolHeard = true;
  btVolHeardMs = millis();
}

// 受信した分を読む（待たない）
static void btVolReceive() {
  static char line[BT_LINE_SIZE];
  static size_t len = 0;
  static bool overflow = false;  // 長すぎる行は、改行まで捨てる
  for (int n = Serial1.available(); n > 0; n--) {
    const int ch = Serial1.read();
    if (ch == '\n') {
      line[len] = '\0';
      if (!overflow && len) btVolLine(line);
      len = 0;
      overflow = false;
    } else if (ch != '\r') {
      if (len < sizeof(line) - 1) line[len++] = (char)ch;
      else overflow = true;
    }
  }
}

static unsigned long btWakeMs = 0;  // 最後に "WAKE" を送った時刻

static void btWakeSend() {
  btWakeMs = millis();
  Serial1.print("\nWAKE\n");  // 先頭の改行は、受信係が起きた直後の読み残しと区切るため
}

// 取りこぼしに備えて、続けて送る
static void btCommandRepeat(const char* command) {
  for (int i = 0; i < BT_COMMAND_REPEAT; i++) {
    Serial1.printf("\n%s\n", command);
    Serial1.flush();
    delay(10);
  }
}

// 復帰した状態（playerRestoreAfterSleep）が決まった後に呼ぶ
void btVolumeInit() {
  Serial1.setRxBufferSize(BT_UART_RX_BUFFER);  // begin より前に呼ぶ
  Serial1.setTxBufferSize(BT_UART_TX_BUFFER);  // 同上
  Serial1.begin(BT_UART_BAUD, SERIAL_8N1, BT_UART_RX_PIN, BT_UART_TX_PIN);
  gpio_set_pull_mode((gpio_num_t)BT_UART_RX_PIN, GPIO_PULLUP_ONLY);  // 未配線のときに、ノイズを拾わないようにする
  if (playerBtMode()) btWakeSend();  // Bluetooth 入力モードで起動したら、すぐに起こす
}

// 受信係があるかを確認する（待たない）。btPowerPoll から、受信した後に呼ぶ
static void btProbePoll() {
  static bool started = false;
  static bool booting = true;    // 起動の確認中
  static bool waiting = false;   // 長押しを受けて、確認中
  static bool reported = false;  // 受信係があったことを、画面とログに反映した
  static unsigned long bootMs = 0, waitMs = 0, pingMs = 0;

  if (btReceiverFound) {
    if (!reported) {
      reported = true;
      displayClearBtNotice();
      Serial.println("BT: receiver found");
    }
    if (btEnterRequest.exchange(false) && !playerBtMode()) {
      playerToggleBt();
      Serial.println("BT: input on");
    }
    return;
  }

  const unsigned long now = millis();
  if (!started) {  // 確認の時間は、メインループが動き始めてから数える
    started = true;
    bootMs = now;
    pingMs = now - BT_PING_MS;
  }
  if (btEnterRequest && !waiting) {
    waiting = true;
    waitMs = now;
    pingMs = now - BT_PING_MS;  // すぐに送る
  }

  bool missing = false;
  if (booting && now - bootMs >= BT_PROBE_BOOT_MS) {
    booting = false;
    Serial.println("BT: no response from receiver");
    if (playerBtMode()) {  // Bluetooth 入力モードで起動したが、受信係が無い
      playerCancelBt();
      missing = true;
    }
  }
  if (waiting && !booting && now - waitMs >= BT_PROBE_RETRY_MS) {
    waiting = false;
    btEnterRequest = false;
    missing = true;
  }
  displaySetBtChecking(waiting || (booting && playerBtMode()));
  if (missing) {
    displayShowBtMissing();
    Serial.println("BT: no receiver");
  }

  if ((booting || waiting) && now - pingMs >= BT_PING_MS) {
    pingMs = now;
    Serial1.print("\nPING\n");  // 先頭の改行は、受信係が起きた直後の読み残しと区切るため
  }
}

// Bluetooth 入力モードで、スマートフォンが接続していない状態が続いたら、モードを抜ける。btPowerPoll から呼ぶ。
// 時間はモード中だけ数える（スリープや再起動の後は、最初から）
static void btNoPhonePoll() {
  static bool counting = false;
  static unsigned long sinceMs = 0;
  const bool connected = btVolHeard && millis() - btVolHeardMs < BT_LINK_TIMEOUT_MS && btVolPhone;
  if (!playerBtMode() || connected) {
    counting = false;
    return;
  }
  if (!counting) {
    counting = true;
    sinceMs = millis();
  } else if (millis() - sinceMs >= BT_NO_PHONE_MS) {
    counting = false;
    playerToggleBt();
    displayShowBtNoPhone();
    Serial.println("BT: no phone, input off");
  }
}

// メインループから呼ぶ（btVolumePoll より前）：受信し、受信係の状態を本体のモードに合わせる。
// モードはボタンのタスクで変わるので、ここで調べて送る
void btPowerPoll() {
  static int lastMode = -1;  // 前回のモード（-1: 起動直後）
  static unsigned long idleMs = 0;
  btVolReceive();
  btProbePoll();  // モードが変わることがあるので、下の判定より先に行う
  // 受信係のファーム更新。更新が UART を使っている間と、Bluetooth 入力モードで起動して更新の確認が
  // 終わるまでは、ほかのコマンドを送らない
  if (btFwPoll(btReceiverFound, playerBtMode() || btEnterRequest) || btFwHoldsBt()) return;
  btNoPhonePoll();  // モードが変わることがあるので、下の判定より先に行う
  const bool awake = btVolLinkReceived;
  btVolLinkReceived = false;
  // モードを抜けるときは、音を下げ終わってから "IDLE" を送る（先に送ると、スマートフォンが一時停止して音が切れる）
  const bool bt = playerBtMode() || playerBtActive();
  const bool changed = lastMode != (int)bt;
  lastMode = bt;
  if (changed) playerSetBtTrack("", "");  // モードに入り直したら、受信係が送り直す

  if (bt) {
    if (changed) {
      btVolHeard = false;  // モードに入る前の受信内容は使わない（次の "LINK" を待つ）
      btVolPhone = false;
      btVolPhoneValue = -1;
      Serial.println("BT: receiver wake");
    }
    if (changed || millis() - btWakeMs >= (btVolHeard ? BT_WAKE_MS : BT_WAKE_FAST_MS)) btWakeSend();
  } else if (changed) {
    btCommandRepeat("IDLE");
    idleMs = millis();
    Serial.println("BT: receiver idle");
  } else if (awake && millis() - idleMs >= BT_IDLE_RETRY_MS) {
    // 受信係が接続を維持している間は毎秒届くので、待たずに1回だけ送り、ログも出さない
    Serial1.print("\nIDLE\n");
    idleMs = millis();
  }
}

// スリープの直前に呼ぶ：受信係を待機させる。この後は何も送らないこと
void btNotifySleep() {
  btFwAbortForSleep();  // ファーム更新中なら、中止する
  btCommandRepeat("SLEEP");
  Serial.println("BT: sleep notified");
}

// メインループから呼ぶ
void btVolumePoll() {
  static unsigned long beatMs = 0;
  static bool beating = false;  // "BT" を送っている
  const int skip = btSkipRequest.exchange(0);  // 送れないときは捨てる（後から曲が飛ばないように）
  if (btFwBusy() || btFwHoldsBt()) return;

  const bool linked = btVolHeard && millis() - btVolHeardMs < BT_LINK_TIMEOUT_MS;
  if (!linked) {
    btVolHeard = false;
    playerSetBtTrack("", "");
  }
  if (!linked || !playerBtMode()) {
    btVolSynced = false;
    beating = false;
    return;
  }

  if (skip && btVolPhone) {
    Serial1.print(skip > 0 ? "NEXT\n" : "PREV\n");
    Serial.println(skip > 0 ? "BT: next track" : "BT: previous track");
  }

  if (!btVolPhone) {
    btVolSynced = false;
  } else if (!btVolSynced) {  // スマートフォンの接続、またはモードに入ったとき：小さいほうに合わせる
    btVolSynced = true;
    btVolSettleMs = millis();
    if (btVolPhoneValue >= 0 && btVolToBody(btVolPhoneValue) < (int)playerVolume) {
      displayAdjustActivity();
      playerSetVolume(btVolToBody(btVolPhoneValue));
    }
    btVolSend();
  } else if ((int)playerVolume != btVolLast && millis() - btVolSentMs >= BT_VOL_SEND_MS) {  // 本体で変えられた
    btVolSend();
  }

  // 音量を合わせた後に送る（受信係が減衰をやめるときに、本体の音量が下がっているように）
  if (!beating || millis() - beatMs >= BT_BEAT_MS) {
    beating = true;
    beatMs = millis();
    Serial1.print("BT\n");
  }
}

#endif  // BT_VOLUME_H
