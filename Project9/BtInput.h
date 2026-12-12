// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BT_INPUT_H
#define BT_INPUT_H

// Bluetooth 入力モード。受信係のESP32（Project10。Bluetooth A2DP の受信）が I2S マスターで送る音声
// （16bit・ステレオ、Philips 形式）を、2つ目の I2S をスレーブの受信にして受け、通常の再生と同じ出力
// （AudioOut.h。音量・スペクトラム・VUメーター・スクリーンセーバー）に流す。
// 受信は再生タスクで行うので、出力のリングに書き込むのは1つのタスクだけのまま。
// Player.h の中（再生タスクの定義の前）で読み込む。

#include <driver/gpio.h>
#include <driver/i2s_std.h>
#include <esp_timer.h>

// 配線（受信係のESP32 → 本体）。変える場合は config.h に同じ名前で #define する
#ifndef BT_I2S_BCLK_PIN
#define BT_I2S_BCLK_PIN 15  // ESP32 の GPIO26
#endif
#ifndef BT_I2S_LRCK_PIN
#define BT_I2S_LRCK_PIN 16  // ESP32 の GPIO25
#endif
#ifndef BT_I2S_DIN_PIN
#define BT_I2S_DIN_PIN 44   // ESP32 の GPIO22。U0RXD だが、シリアルは USB（CDCOnBoot=cdc）なので使える
#endif
#ifndef BT_I2S_PORT
#define BT_I2S_PORT I2S_NUM_1  // 出力（PCM5102A）が使わないほうの I2S
#endif

static const int BT_BLOCK_FRAMES = 240;            // 1回に受信するフレーム数
static const uint32_t BT_SIGNAL_TIMEOUT_MS = 300;  // この時間データが来なければ「受信なし」
static const uint32_t BT_RATE_WINDOW_US = 1000000; // サンプリング周波数を測る間隔
// 送り側と出力のクロックは別なので、出力のバッファの量が少しずつずれる。量を見て調整する（単位はフレーム）
static const uint32_t BT_FILL_LOW = 1536;          // これより少なければ、1ブロックに1フレーム足す
static const uint32_t BT_FILL_HIGH = 6144;         // これより多ければ、1ブロックから1フレーム減らす
static const uint32_t BT_FILL_MAX = 16384;         // これより多ければ、ブロックごと捨てる（遅れが大きくならないように）

static volatile bool btSignal = false;  // 受信係から音声が届いている
static volatile bool btActive = false;  // Bluetooth 入力の処理中（モードを抜けるときは、音を下げ終わるまで）

bool playerBtReceiving() { return btSignal; }
bool playerBtActive() { return btActive; }

static bool btAborted() { return reqStop || !reqBt; }
static bool btRateAborted() { return btAborted() || audioOutPauseDone(); }

// I2S をスレーブの受信で開く。失敗したら nullptr
static i2s_chan_handle_t btOpenI2s() {
  const gpio_num_t pins[] = { (gpio_num_t)BT_I2S_BCLK_PIN, (gpio_num_t)BT_I2S_LRCK_PIN, (gpio_num_t)BT_I2S_DIN_PIN };
  for (gpio_num_t pin : pins) gpio_reset_pin(pin);

  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(BT_I2S_PORT, I2S_ROLE_SLAVE);
  chan.dma_desc_num = 6;
  chan.dma_frame_num = BT_BLOCK_FRAMES;
  i2s_chan_handle_t rx = nullptr;
  if (i2s_new_channel(&chan, nullptr, &rx) != ESP_OK) return nullptr;

  i2s_std_config_t cfg = {};
  // スレーブでも内部のクロックは必要。想定する最も高い周波数（48kHz）に合わせる
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000);
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  cfg.gpio_cfg.bclk = pins[0];
  cfg.gpio_cfg.ws = pins[1];
  cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  cfg.gpio_cfg.din = pins[2];
  if (i2s_channel_init_std_mode(rx, &cfg) != ESP_OK) {
    i2s_del_channel(rx);
    return nullptr;
  }
  // 受信係がつながっていないときに、ノイズをクロックとして拾わないようにする
  for (gpio_num_t pin : pins) gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
  if (i2s_channel_enable(rx) != ESP_OK) {
    i2s_del_channel(rx);
    return nullptr;
  }
  return rx;
}

// Bluetooth 入力モード（再生タスクから呼ぶ）。モードを抜けるか、スリープの指示があるまで戻らない
static void btRun() {
  Serial.println("BT input: start");
  btActive = true;
  nasDisconnect();
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  if (!resumeTrack.length()) resumeTrack = currentUrl;  // モードを抜けたら、この曲から再生する
  currentUrl = "";
  currentIndex = -1;
  playerError = "";
  xSemaphoreGive(playerMutex);
  positionNewTrack();  // 再生位置とシークは無し
  displayTrackGap();   // 変更された表示設定を保存する
  playerSaveBtMode();  // 前の音は消してあるので、ここで書き込む
  playerSaveVolume();
  btSignal = false;
  playerRate = 0;
  playerBitrate = 0;
  playerBits = 0;
  playerChannels = 0;
  playerState = PLAYER_IDLE;
  audioOutFlush(false, true);  // 受けた音は、音が出始めたところからフェードインする
  playerResume();

  static int16_t buf[(BT_BLOCK_FRAMES + 1) * 2];  // 1フレーム足せるように、1つ余分に取る
  i2s_chan_handle_t rx = btOpenI2s();
  if (!rx) {
    Serial.println("BT input: I2S setup failed");
    setPlayerError("Bluetooth: I2S setup failed");
    playerState = PLAYER_ERROR;
    while (!btAborted()) delay(50);
  }

  uint32_t rate = 44100, lastMeasured = 0;
  int64_t windowStartUs = 0;  // 0: 測っていない
  uint32_t windowFrames = 0;
  bool windowSkip = true;     // 受け始めの区間は、たまっていた分が混ざるので使わない
  unsigned long lastDataMs = millis();
  unsigned long statMs = millis();
  uint32_t dropped = 0, added = 0;

  bool leaving = false;  // モードを抜けるために、音を下げている

  while (rx && !reqStop) {
    // モードを抜けるときは、受信を続けながら音を下げる（出力のバッファには、下げ終わるまでの分がたまっていない）
    if (!leaving && !reqBt) {
      leaving = true;
      audioOutSwitchFade();
    }
    if (leaving && audioOutSwitchFadeDone()) break;

    // 一時停止でフェードアウトし終えたら、残りを捨てる（再開したときに古い音を出さない）
    if (audioOutPauseDone() && !audioOutDrained()) audioOutFlush(true);

    size_t got = 0;
    i2s_channel_read(rx, buf, BT_BLOCK_FRAMES * 2 * sizeof(int16_t), &got, 100);  // クロックが無ければ時間切れで戻る
    int frames = got / (2 * sizeof(int16_t));
    if (frames == 0) {
      if (millis() - lastDataMs > BT_SIGNAL_TIMEOUT_MS) {
        if (btSignal) {
          Serial.println("BT input: no signal");
          i2s_channel_disable(rx);  // 次に届いたときに、区切りの位置を合わせ直す
          i2s_channel_enable(rx);
        }
        btSignal = false;
        windowStartUs = 0;
        windowSkip = true;
        playerState = playerPaused ? PLAYER_PAUSED : PLAYER_IDLE;
      }
      delay(1);
      continue;
    }
    lastDataMs = millis();
    if (!btSignal) {
      btSignal = true;
      Serial.println("BT input: signal detected");
    }

    // 届くフレームの数から、サンプリング周波数（44.1kHz か 48kHz）を判断する。2回続けて同じ結果なら切り替える
    const int64_t nowUs = esp_timer_get_time();
    if (!windowStartUs) {
      windowStartUs = nowUs;
      windowFrames = 0;
    } else {
      windowFrames += frames;
      const int64_t elapsed = nowUs - windowStartUs;
      if (elapsed >= BT_RATE_WINDOW_US) {
        const uint32_t hz = (uint32_t)((uint64_t)windowFrames * 1000000 / elapsed);
        if (!windowSkip && hz > 40000 && hz < 52000) {
          const uint32_t measured = hz > 46050 ? 48000 : 44100;
          if (measured != rate && measured == lastMeasured) {
            rate = measured;
            Serial.printf("BT input: %u Hz (measured %u Hz)\n", (unsigned)rate, (unsigned)hz);
          }
          lastMeasured = measured;
        }
        windowSkip = false;
        windowStartUs = nowUs;
        windowFrames = 0;
      }
    }

    if (audioOutPauseDone()) {  // 一時停止中は、受けた音を捨てる（フェードアウトし終えるまでは出力する）
      playerState = PLAYER_PAUSED;
      continue;
    }
    playerState = playerPaused ? PLAYER_PAUSED : PLAYER_PLAYING;
    if (!audioOutSetRate(rate, btRateAborted)) continue;
    setTrackFormat(rate, 16, 2);

    const uint32_t used = audioOutUsed();
    if (used > BT_FILL_MAX) {
      dropped += frames;
      continue;
    }
    if (used > BT_FILL_HIGH && frames > 1) {
      frames--;
      dropped++;
    } else if (used < BT_FILL_LOW) {
      buf[frames * 2] = buf[frames * 2 - 2];
      buf[frames * 2 + 1] = buf[frames * 2 - 1];
      frames++;
      added++;
    }
    audioOutPush((const uint8_t*)buf, frames, 16, 2, btAborted);

    if (millis() - statMs >= 10000) {
      Serial.printf("BT input: %u Hz, buffer %u frames, added %u, dropped %u\n", (unsigned)rate, (unsigned)audioOutUsed(),
                    (unsigned)added, (unsigned)dropped);
      added = dropped = 0;
      statMs = millis();
    }
  }

  if (!reqStop) playerFadeFlush();  // 通常の再生に戻る前に、残りを捨てる（スリープの前は出力タスクが音を下げる）
  btActive = false;
  if (rx) {
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
  }
  btSignal = false;
  playerRate = 0;
  playerBits = 0;
  playerChannels = 0;
  playerState = PLAYER_IDLE;
  Serial.println("BT input: stop");
  if (reqStop) return;
  playerSaveBtMode();  // 音は消してあるので、ここで書き込む
  playerSaveVolume();
  // モード中に受け付けた曲の操作は捨てる
  reqNext = false;
  reqPrev = false;
  int selected, step;
  takeFolderRequest(selected, step);
  takeTrackRequest();
  setPlayerError("");
  playerResume();
  audioOutPrime();
}

#endif  // BT_INPUT_H
