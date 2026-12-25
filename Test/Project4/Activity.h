// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef ACTIVITY_H
#define ACTIVITY_H

// 無音が続いたときの自動スリープの、時間を数えるところ。次のときに数え直す：
//   ・音を出している（AudioOut.h）
//   ・スイッチや Web 画面で操作した（Buttons.h、Project4.ino）
//   ・Web の診断画面を表示している（Project4.ino の /api/diag）
//   ・SFTP の要求を処理した（Sftp.h）
//   ・寝ると困る処理の間（Sleep.h）
// AUTO_SLEEP_MS の間どれも無ければ、スリープする（判定は Sleep.h）。

#include <Arduino.h>
#include "config.h"

// 自動でスリープするまでの時間（ミリ秒。0 なら自動ではスリープしない）。config.h に定義が無いときの値
#ifndef AUTO_SLEEP_MS
#define AUTO_SLEEP_MS (3 * 60 * 1000UL)
#endif

static volatile uint32_t activityMs = 0;  // 最後に数え直した時刻。複数のタスクから書く

static inline void activityNote() { activityMs = millis(); }

#endif  // ACTIVITY_H
