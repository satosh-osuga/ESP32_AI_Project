// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef ACTIVITY_H
#define ACTIVITY_H

// SFTP の要求を処理した時刻。Project9/Activity.h をもとにした。
// 操作や転送がある間は、自動スリープと電波強度のスキャン、天気・地震情報の取得を待たせる（接続しているだけなら、待たせない）。
// ボタンの操作は、減光の判定にも使うので Project11.ino で別に数える。

#include <Arduino.h>

static volatile uint32_t activityMs = 0;  // 0 なら、まだ無い

static inline void activityNote() { activityMs = millis(); }

// 最後の要求から ms ミリ秒たっていない
static inline bool activityWithin(uint32_t ms) { return activityMs != 0 && millis() - activityMs < ms; }

#endif  // ACTIVITY_H
