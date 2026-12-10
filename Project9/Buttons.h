// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BUTTONS_H
#define BUTTONS_H

// 押しボタン（内蔵プルアップ、押下でLOW）：音量下げ・音量上げ・再生/一時停止（長押しで Bluetooth 入力の切り替え）・前/次フォルダー・
// 画面モード（長押しでスリープ）・画面輝度（画面モードとの同時押しで診断画面）
// Bluetooth 入力モード中の前/次フォルダーは、スマートフォンの前の曲/次の曲になる
// 自動表示のスクリーンセーバー中は、音量と画面輝度は閉じずに操作でき、ほかのボタンは解除だけを行う
// （画面モードの長押しスリープと、画面輝度との同時押しは効く）
// GPIO割り込み（両エッジ）で専用タスクを起こして処理する。メインループがWeb/SFTPで
// 止まっていても反応する。操作が無い間、タスクは割り込みを待って停止している。
// Player.h の後に include する。

#include <driver/rtc_io.h>
#include "config.h"
#include "Player.h"
#include "Display.h"
#include "BtVolume.h"

struct Button {
  uint8_t pin;
  bool canRepeat;              // 長押しで連続入力するボタンか
  bool repeat;                 // 今の押下で連続入力するか
  bool pressed;                // チャタリング除去後の状態（true=押下）
  bool settling;               // エッジを検出し、安定待ちの状態
  unsigned long changedMs;     // 最後にエッジを検出した時刻
  unsigned long nextRepeatMs;  // 次の連続入力の時刻
  bool longPress;              // 短押し（離したとき）と長押し（押し続けて SW_LONG_PRESS_MS 後）を区別するボタンか
  bool longFired;              // 今の押下で長押しの処理を済ませたか
  unsigned long pressStartMs;  // 押し始めた時刻
  bool wakeOnly;               // 今の押下はスクリーンセーバーの解除だけ（画面モードで使う）
};

const unsigned long SW_LONG_PRESS_MS = 700;    // 長押しとみなす時間
const unsigned long SW_BT_LOCK_MS = 3000;      // Bluetooth 入力を切り替えた後、次の切り替えを受け付けない時間
const unsigned long SW_FOLDER_LOCK_MS = 1000;  // 前/次フォルダーを受け付けた後、次の操作を受け付けない時間（前後で共通）

static Button buttons[] = {
  { SW_VOL_DOWN_PIN, true, true, false, false, 0, 0 },
  { SW_VOL_UP_PIN, true, true, false, false, 0, 0 },
  { SW_PLAY_PIN, false, false, false, false, 0, 0, true },  // 短押し:再生/一時停止、長押し:Bluetooth 入力の切り替え
  { SW_PREV_FOLDER_PIN, false, false, false, false, 0, 0 },
  { SW_NEXT_FOLDER_PIN, false, false, false, false, 0, 0 },
  { SW_ONBOARD_PLAY_PIN, false, false, false, false, 0, 0 },
  { SW_MODE_PIN, false, false, false, false, 0, 0, true },  // 短押し:表示モード、長押し:スリープ
  { SW_BRIGHTNESS_PIN, false, false, false, false, 0, 0 },
};
static const int BUTTON_COUNT = sizeof(buttons) / sizeof(buttons[0]);

static TaskHandle_t buttonTaskHandle = nullptr;
static volatile bool buttonSleepRequested = false;  // スリープの指示（実行はメインループ）

// 割り込みハンドラ：どのボタンが変化したかをビットでタスクに通知するだけ
static void IRAM_ATTR buttonIsr(void* arg) {
  BaseType_t woken = pdFALSE;
  xTaskNotifyFromISR(buttonTaskHandle, 1u << (uintptr_t)arg, eSetBits, &woken);
  portYIELD_FROM_ISR(woken);
}

// 自動表示のスクリーンセーバーを閉じずに操作できるボタン
static bool keepsSaver(uint8_t pin) {
  return pin == SW_VOL_DOWN_PIN || pin == SW_VOL_UP_PIN || pin == SW_BRIGHTNESS_PIN;
}

// ボタンが押された（または連続入力の）ときの処理
static void onButton(uint8_t pin) {
  if (keepsSaver(pin)) displayAdjustActivity();
  else displayUserActivity();
  if (pin == SW_MODE_PIN) {  // 短押し
    displayCycleMode();
    Serial.printf("SW: display mode %d\n", (int)displayMode);
    return;
  }
  if (pin == SW_BRIGHTNESS_PIN) {
    displayCycleBrightness();
    Serial.printf("SW: brightness level %d\n", (int)displayLevel);
    return;
  }
  if (pin == SW_PREV_FOLDER_PIN || pin == SW_NEXT_FOLDER_PIN) {
    static bool accepted = false;
    static unsigned long acceptedMs = 0;
    if (accepted && millis() - acceptedMs < SW_FOLDER_LOCK_MS) return;
    accepted = true;
    acceptedMs = millis();
    const int step = pin == SW_NEXT_FOLDER_PIN ? 1 : -1;
    if (playerBtMode()) {
      btRequestSkip(step);  // 送ったときのログは btVolumePoll が出す
      return;
    }
    playerStepFolder(step);
    Serial.println(step > 0 ? "SW: next folder" : "SW: previous folder");
    return;
  }
  if (pin == SW_PLAY_PIN || pin == SW_ONBOARD_PLAY_PIN) {
    playerTogglePause();
    Serial.println(playerPaused ? "SW: pause" : "SW: play");
    return;
  }
  playerSetVolume((int)playerVolume + (pin == SW_VOL_UP_PIN ? SW_VOLUME_STEP : -SW_VOLUME_STEP));
  Serial.printf("SW: volume %u\n", (unsigned)playerVolume);
}

// 長押しされたときの処理（再生/一時停止：Bluetooth 入力の切り替え、画面モード切替：スリープ）
static void onLongPress(uint8_t pin) {
  if (pin == SW_PLAY_PIN) {
    static bool toggled = false;
    static unsigned long toggledMs = 0;
    if (toggled && millis() - toggledMs < SW_BT_LOCK_MS) return;  // longFired 済みなので、離しても短押しにならない
    toggled = true;
    toggledMs = millis();
    displayUserActivity();
    playerToggleBt();
    Serial.println(playerBtMode() ? "SW: Bluetooth input on" : "SW: Bluetooth input off");
    return;
  }
  buttonSleepRequested = true;
  Serial.println("SW: sleep");
}

// 画面モード切替と画面輝度切替は、同時押し（診断画面の切り替え）と区別するため、離したときに処理する。
// longFired は、今の押下の処理を済ませた（同時押し・長押しに使った）ことを表す
static void updateChordButton(Button& b, bool level, unsigned long now) {
  if (!level) {
    if (!b.longFired && !b.wakeOnly) onButton(b.pin);
    return;
  }
  b.pressStartMs = now;
  b.longFired = false;
  b.wakeOnly = b.pin == SW_MODE_PIN && displaySaverShowing();
  if (b.wakeOnly) {
    displayUserActivity();
    Serial.println("SW: screen saver off");
  }
  const uint8_t otherPin = b.pin == SW_MODE_PIN ? SW_BRIGHTNESS_PIN : SW_MODE_PIN;
  for (Button& other : buttons) {
    if (other.pin != otherPin || !other.pressed) continue;
    b.longFired = true;
    other.longFired = true;
    displayUserActivity();
    displayToggleDiag();
    Serial.println("SW: diagnostics");
  }
}

// 安定時間が経過したボタンの状態確定と、長押しの連続入力を処理する
static void updateButton(Button& b, unsigned long now) {
  if (b.settling) {
    if (now - b.changedMs < SW_DEBOUNCE_MS) return;
    b.settling = false;
    bool level = digitalRead(b.pin) == LOW;
    if (level != b.pressed) {
      b.pressed = level;
      if (b.pin == SW_MODE_PIN || b.pin == SW_BRIGHTNESS_PIN) {
        updateChordButton(b, level, now);
        return;
      }
      if (level) {
        b.nextRepeatMs = now + SW_REPEAT_DELAY_MS;
        b.pressStartMs = now;
        b.longFired = false;
        b.wakeOnly = displaySaverShowing() && !keepsSaver(b.pin);
        if (b.wakeOnly) {  // 解除だけ（長押しは効く）
          displayUserActivity();
          Serial.println("SW: screen saver off");
        } else if (!b.longPress) {
          onButton(b.pin);
        }
      } else {
        // 長押しを区別するボタンの短押しは、離したときに処理する
        if (b.longPress && !b.longFired && !b.wakeOnly) onButton(b.pin);
        b.repeat = b.canRepeat;
      }
      return;
    }
  }
  if (b.pressed && b.longPress && !b.longFired && now - b.pressStartMs >= SW_LONG_PRESS_MS) {
    b.longFired = true;
    onLongPress(b.pin);
  }
  if (b.pressed && b.repeat && (long)(now - b.nextRepeatMs) >= 0) {
    b.nextRepeatMs = now + SW_REPEAT_INTERVAL_MS;
    onButton(b.pin);
  }
}

// 次に時間で処理すべきことがあるまでの待ち時間（無ければ割り込みが来るまで待つ）
static TickType_t nextWaitTicks(unsigned long now) {
  long wait = -1;
  for (const Button& b : buttons) {
    long remain;
    if (b.settling) remain = (long)(b.changedMs + SW_DEBOUNCE_MS - now);
    else if (b.pressed && b.repeat) remain = (long)(b.nextRepeatMs - now);
    else if (b.pressed && b.longPress && !b.longFired) remain = (long)(b.pressStartMs + SW_LONG_PRESS_MS - now);
    else continue;
    if (remain < 0) remain = 0;
    if (wait < 0 || remain < wait) wait = remain;
  }
  if (wait < 0) return portMAX_DELAY;
  TickType_t ticks = pdMS_TO_TICKS(wait);
  return ticks > 0 ? ticks : 1;
}

static void buttonTask(void*) {
  for (;;) {
    uint32_t bits = 0;
    xTaskNotifyWait(0, UINT32_MAX, &bits, nextWaitTicks(millis()));
    unsigned long now = millis();
    for (int i = 0; i < BUTTON_COUNT; i++) {
      if (bits & (1u << i)) {  // エッジのたびに安定待ちをやり直す（チャタリング除去）
        buttons[i].settling = true;
        buttons[i].changedMs = now;
      }
      updateButton(buttons[i], now);
    }
  }
}

// ピン・タスク・割り込みを設定する。起動時点で押されているボタンは、一度離すまで反応しない
// （スリープから復帰するときに押したままでも、モード切替や再スリープにはならない）
bool buttonsInit() {
  rtc_gpio_deinit((gpio_num_t)SW_MODE_PIN);  // スリープ復帰に使った設定を解除して、通常のGPIOに戻す
  for (Button& b : buttons) pinMode(b.pin, INPUT_PULLUP);
  delay(5);  // プルアップで電位が安定するのを待つ
  for (Button& b : buttons) {
    b.pressed = digitalRead(b.pin) == LOW;
    b.repeat = b.canRepeat && !b.pressed;
    b.longFired = b.pressed;  // 起動時に押されていた場合は、離すまで長押しとして扱わない
  }
  if (xTaskCreatePinnedToCore(buttonTask, "buttons", SW_TASK_STACK, nullptr, SW_TASK_PRIORITY,
                              &buttonTaskHandle, 1) != pdPASS) {
    return false;
  }
  for (int i = 0; i < BUTTON_COUNT; i++) {
    attachInterruptArg(digitalPinToInterrupt(buttons[i].pin), buttonIsr, (void*)(uintptr_t)i, CHANGE);
  }
  // 初期状態の読み取りから割り込み設定までの間の変化を取りこぼさないよう、一度全ボタンを確認する
  xTaskNotify(buttonTaskHandle, (1u << BUTTON_COUNT) - 1, eSetBits);
  return true;
}

#endif  // BUTTONS_H
