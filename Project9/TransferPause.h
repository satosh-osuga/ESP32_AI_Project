// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef TRANSFER_PAUSE_H
#define TRANSFER_PAUSE_H

// SFTP で大きなファイルを転送している間、再生を一時停止する（フラッシュの読み書きで、音とスペクトラムが乱れるため）。
// 読み書きが TRANSFER_RESUME_MS 無くなったら、自動で止めたものだけを再開する。すぐに再開しないのは、
// 複数のファイルを続けて送るときに、ファイルの間で再生と停止をくり返さないため。
// 転送中に再生・一時停止の操作があれば、その操作を優先し、その一続きの転送では、もう止めない（再開もしない）。
// ここの変数は loopTask だけが触る。自動で止めたままかどうかは Player.h が持つ（playerAutoPaused）。

#include "Player.h"
#include "TransferState.h"

const unsigned long TRANSFER_RESUME_MS = 3000;     // 読み書きが無いまま、この時間がたったら再開する
const unsigned long TRANSFER_FADE_WAIT_MS = 800;   // 一時停止のフェードアウト（0.5秒）が終わるのを待つ時間の上限

static bool transferStreak = false;         // 一続きの転送の途中
static bool transferPausedPlayer = false;   // 再生を自動で止めた
static bool transferUserChoice = false;     // 転送中に操作があったので、この一続きの転送では止めない
static unsigned long transferIoMs = 0;      // 最後に読み書きした時刻

// 自動で止めた後に、ほかの操作で再生の状態が変わっていれば、その操作に任せる
static void transferCheckUserChoice() {
  if (!transferPausedPlayer || playerAutoPaused()) return;
  transferPausedPlayer = false;
  transferUserChoice = true;
}

// 読み書きの前に呼ぶ。end は、読み書きする範囲の終わり（ファイルの先頭からの位置）。大きなファイルでなければ何もしない。
// 再生を止めたときだけ、音が消えるまで待つ（フェードアウトの間に書き込むと、音が乱れる）
static void transferPauseBegin(const TransferFile& f, uint64_t end) {
  if (!(f.sized && f.total > TRANSFER_SHOW_OVER) && end <= TRANSFER_SHOW_OVER) return;
  transferStreak = true;
  transferIoMs = millis();
  transferCheckUserChoice();
  if (transferPausedPlayer || transferUserChoice) return;
  if (playerState != PLAYER_PLAYING && playerState != PLAYER_BUFFERING && playerState != PLAYER_CONNECTING) return;
  if (!playerAutoPause()) return;  // はじめから一時停止中
  transferPausedPlayer = true;
  Serial.println("SFTP: playback paused");
  const unsigned long startMs = millis();
  while (playerAutoPaused() && !audioOutPauseDone() && millis() - startMs < TRANSFER_FADE_WAIT_MS) delay(5);
  transferIoMs = millis();
}

// 読み書きの後に呼ぶ（時間のかかった読み書きを、転送が止まった時間に数えない）
static void transferPauseEnd() {
  if (transferStreak) transferIoMs = millis();
}

// メインループから毎回呼ぶ。転送が終わっていれば再開する（切断や失敗で終わったときも同じ）。
// hold が true の間（バッテリー診断画面の表示中）は、再開を待つ
static void transferPausePoll(bool hold) {
  transferCheckUserChoice();
  if (transferStreak && millis() - transferIoMs >= TRANSFER_RESUME_MS) transferStreak = false;
  if (transferStreak) return;
  transferUserChoice = false;
  if (!transferPausedPlayer || hold) return;
  transferPausedPlayer = false;
  if (playerAutoResume()) Serial.println("SFTP: playback resumed");
}

#endif  // TRANSFER_PAUSE_H
