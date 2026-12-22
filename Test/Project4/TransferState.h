// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef TRANSFER_STATE_H
#define TRANSFER_STATE_H

// SFTP のファイル転送の大きさの記録。TransferPause.h が、大きなファイルの転送かどうかを調べるのに使う。
// 記録は loopTask（Sftp.h から呼ぶ）だけが触る。
// 受信の総量は、ファイルを開く要求に大きさが付いているときだけ分かる。

#include <Arduino.h>

const uint32_t TRANSFER_SHOW_OVER = 32768;    // この大きさ（バイト）を超えるファイルの転送中に、再生を一時停止する

// 開いているファイル1つ分の進み具合
struct TransferFile {
  bool receiving = false;  // 本体が受け取る（false なら、本体から送る）
  bool sized = false;      // total が分かっている
  bool failed = false;     // 途中で失敗した
  uint32_t total = 0;      // ファイル全体の大きさ
  uint32_t done = 0;       // 転送が済んだ、ファイルの先頭からの位置の最大値（途中から再開しても、正しい割合になる）
};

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
  if (f.done > f.total) f.sized = false;  // 知らされた大きさを超えたら、総量は正しくない
}

// 転送に失敗したか、途中で切断された
static void transferFailed(TransferFile& f) {
  f.failed = true;
}

#endif  // TRANSFER_STATE_H
