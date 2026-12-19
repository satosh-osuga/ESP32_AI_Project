// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef TRANSFER_STATE_H
#define TRANSFER_STATE_H

// SFTP のファイル転送の進み具合の記録。Project11/TransferBar.h の記録の部分をもとにした。
// 記録は loopTask（core 1。Sftp.h から呼ぶ）、表示は画面のタスク（core 0。Display.h）で行う。
// TransferFile と transferOwner は loopTask だけが触り、画面のタスクには、排他して写した値（TransferStatus）だけを渡す。
// 受信の総量は、ファイルを開く要求に大きさが付いているときだけ分かる。分からなければ、割合の代わりに、受け取った量を出す。

#include <Arduino.h>

const uint32_t TRANSFER_SHOW_OVER = 32768;    // この大きさ（バイト）を超えるファイルの転送中に、進捗のバーを出す
const unsigned long TRANSFER_DRAW_MS = 500;   // 進捗の表示を変える間隔の下限（変わると全画面の描き直しになるため）
const unsigned long TRANSFER_DONE_MS = 2000;  // 転送が終わった後に、100% を見せる時間（表示を変える間隔の分、前後する）
const unsigned long TRANSFER_STALL_MS = 5000; // 転送が止まったまま、この時間がたったら、バーを消す（動き出せば、また出す）

// 開いているファイル1つ分の進み具合
struct TransferFile {
  bool receiving = false;  // 本体が受け取る（false なら、本体から送る）
  bool sized = false;      // total が分かっている
  bool failed = false;     // 途中で失敗した
  uint32_t total = 0;      // ファイル全体の大きさ
  uint32_t done = 0;       // 転送が済んだ、ファイルの先頭からの位置の最大値（途中から再開しても、正しい割合になる）
};

// 画面のタスクへ渡す値
struct TransferStatus {
  bool visible = false;    // 表示する
  bool finished = false;   // 最後まで転送して閉じた（少しの間、100% を見せる）
  bool receiving = false;
  bool sized = false;
  uint32_t total = 0;
  uint32_t done = 0;
  unsigned long ms = 0;    // 最後に動いたか、閉じた時刻
};

static const TransferFile* transferOwner = nullptr;  // 最後に動いた、転送中のファイル。無ければ nullptr
static TransferStatus transferStatus;                // transferMux で守る
static portMUX_TYPE transferMux = portMUX_INITIALIZER_UNLOCKED;

// ---------- 記録（loopTask） ----------
static void transferPublish(const TransferFile& f, bool visible, bool finished) {
  TransferStatus s;
  s.visible = visible;
  s.finished = finished;
  s.receiving = f.receiving;
  s.sized = f.sized;
  s.total = f.total;
  s.done = f.done;
  s.ms = millis();
  portENTER_CRITICAL(&transferMux);
  transferStatus = s;
  portEXIT_CRITICAL(&transferMux);
}

// ファイルを開いた。総量が分からないときは、sized を false にする
static TransferFile transferOpened(bool receiving, bool sized, uint64_t total) {
  TransferFile f;
  f.receiving = receiving;
  f.sized = sized && total <= UINT32_MAX;
  f.total = f.sized ? (uint32_t)total : 0;
  return f;
}

// ファイルの end（先頭からの位置）まで転送した
static void transferMoved(TransferFile& f, uint64_t end) {
  if (end > f.done) f.done = (uint32_t)min(end, (uint64_t)UINT32_MAX);
  if (f.done > f.total) f.sized = false;  // 知らされた大きさを超えたら、割合は正しくない
  if (f.failed || (f.sized ? f.total : f.done) <= TRANSFER_SHOW_OVER) return;
  transferOwner = &f;
  transferPublish(f, true, false);
}

// 転送に失敗したか、途中で切断された
static void transferFailed(TransferFile& f) {
  f.failed = true;
  if (transferOwner != &f) return;
  transferOwner = nullptr;
  transferPublish(f, false, false);
}

// ファイルを閉じた。最後まで転送していなければ（中断したときなど）、100% は見せない
static void transferClosed(const TransferFile& f) {
  if (transferOwner != &f) return;
  transferOwner = nullptr;
  const bool finished = f.sized && f.done >= f.total;
  transferPublish(f, finished, finished);
}

// ---------- 読み出し（画面のタスク） ----------
// 今の状態の写しを返す。100% を見せ終わったか、転送が止まっていれば、visible を false にする
static TransferStatus transferRead() {
  portENTER_CRITICAL(&transferMux);
  TransferStatus s = transferStatus;
  portEXIT_CRITICAL(&transferMux);
  if (!s.visible) return s;
  // 今の時刻は、写しを取った後で読む（先に読むと、その間に記録が新しくなったときに、差が負になる）
  const unsigned long elapsed = millis() - s.ms;
  if (elapsed >= (s.finished ? TRANSFER_DONE_MS : TRANSFER_STALL_MS)) s.visible = false;
  return s;
}

#endif  // TRANSFER_STATE_H
