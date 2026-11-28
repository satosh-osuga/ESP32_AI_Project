#ifndef BUTTONS_H
#define BUTTONS_H

// 押しボタン（内蔵プルアップ、押下でLOW）：音量下げ・音量上げ・再生/一時停止
// Player.h の後に include する。

#include "config.h"
#include "Player.h"

struct Button {
  uint8_t pin;
  bool repeat;                 // 長押しで連続入力するか
  bool raw;                    // 直近の読み取り値（true=押下）
  bool pressed;                // チャタリング除去後の状態
  unsigned long changedMs;     // rawが変化した時刻
  unsigned long nextRepeatMs;  // 次の連続入力の時刻
};

static Button buttons[] = {
  { SW_VOL_DOWN_PIN, true, false, false, 0, 0 },
  { SW_VOL_UP_PIN, true, false, false, 0, 0 },
  { SW_PLAY_PIN, false, false, false, 0, 0 },
};

// ピンを設定する。起動時点で押されているボタンは、一度離すまで反応しない
void buttonsInit() {
  for (Button& b : buttons) pinMode(b.pin, INPUT_PULLUP);
  delay(5);  // プルアップで電位が安定するのを待つ
  for (Button& b : buttons) {
    b.raw = b.pressed = digitalRead(b.pin) == LOW;
    b.repeat = b.repeat && !b.pressed;
  }
}

// ボタンが押された（または連続入力の）ときの処理
static void onButton(uint8_t pin) {
  if (pin == SW_PLAY_PIN) {
    playerTogglePause();
    Serial.println(playerPaused ? "SW: pause" : "SW: play");
    return;
  }
  playerSetVolume((int)playerVolume + (pin == SW_VOL_UP_PIN ? SW_VOLUME_STEP : -SW_VOLUME_STEP));
  Serial.printf("SW: volume %u\n", (unsigned)playerVolume);
}

// メインループから呼ぶ
void buttonsPoll() {
  unsigned long now = millis();
  for (Button& b : buttons) {
    bool raw = digitalRead(b.pin) == LOW;
    if (raw != b.raw) {
      b.raw = raw;
      b.changedMs = now;
    }
    if (now - b.changedMs < SW_DEBOUNCE_MS) continue;

    if (raw != b.pressed) {
      b.pressed = raw;
      if (raw) {
        b.nextRepeatMs = now + SW_REPEAT_DELAY_MS;
        onButton(b.pin);
      } else {
        b.repeat = (b.pin != SW_PLAY_PIN);
      }
    } else if (b.pressed && b.repeat && (long)(now - b.nextRepeatMs) >= 0) {
      b.nextRepeatMs = now + SW_REPEAT_INTERVAL_MS;
      onButton(b.pin);
    }
  }
}

#endif  // BUTTONS_H
