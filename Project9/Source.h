// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SOURCE_H
#define SOURCE_H

// 再生データの取得元の共通インターフェース

#include <stddef.h>
#include <stdint.h>

class AudioSource {
public:
  virtual ~AudioSource() {}
  // 届いている分だけを読む（待たない）。>0: 読んだバイト数、0: まだ無い、<0: エラー
  virtual int read(uint8_t* dst, size_t max) = 0;
  // 終端まで読み終えた
  virtual bool ended() = 0;
  // 一時停止中に呼ぶ（接続の維持）
  virtual void idle() {}
  // ファイル全体のバイト数（0: 不明）
  virtual uint32_t length() const { return 0; }
  // 途中の位置から読み直せるか
  virtual bool seekable() const { return false; }
  // 読む位置を移す。失敗したら false（元の位置のまま読み続けられる）
  virtual bool seek(uint32_t offset) { return false; }
};

#endif  // SOURCE_H
