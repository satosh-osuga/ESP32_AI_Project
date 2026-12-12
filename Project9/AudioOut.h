// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef AUDIO_OUT_H
#define AUDIO_OUT_H

// 音声の出力。デコードした音声を外部RAMのリングバッファにため、専用タスクがI2S（32bit・ステレオ）へ送る。
// 出力で待っている間も再生タスクは受信を続けられるので、データ量の多い形式（96kHz/24bitのFLACなど）でも途切れにくい。
// 16/24/32bit の音声は、32bit の上位に詰めて出力する。
// 書き込むのは再生タスク、読み出すのは出力タスクだけ。Player.h の中（playerPaused、playerVolume の定義より後）で読み込む。

#include <atomic>
#include <driver/gpio.h>
#include "Activity.h"

static const uint32_t PCM_RING_FRAMES = 65536;  // 左右1組を1フレームとする（512KB。96kHzで約0.7秒分）。2のべき乗にすること
static const int PCM_OUT_FRAMES = 240;          // 1回にI2Sへ送るフレーム数（DMAバッファ1個分）

// 出し始めは、少したまるまで待つ（デコードの出だしは間隔が空くことがあり、すぐ出すと一瞬途切れる）
static const uint32_t PCM_START_FRAMES = 4096;   // 44.1kHzで約0.09秒分
static const uint32_t PCM_START_WAIT_MS = 100;   // たまらなくても、この時間が過ぎたら出す（曲の終わりの短い残りなど）
// シークや曲の操作の直後は、受信とデコードの余裕が少ないので、多めにためてから出す（audioOutPrime で指定する）
static const uint32_t PCM_PRIME_MS = 300;        // ためる音声の長さ（リングの半分まで）
static const uint32_t PCM_PRIME_WAIT_MS = 800;   // たまらなくても、この時間が過ぎたら出す

// 一時停止は音量を下げながら止め（フェードアウト）、再開は上げながら出す（フェードイン）。
// 長さは時間で指定するので、サンプリング周波数が違っても同じになる。
// Bluetooth 入力の切り替えも同じ長さで下げ、切り替え後は、音が出始めたところから上げる
static const uint32_t PCM_PAUSE_FADE_OUT_MS = 500;  // 一時停止のフェードアウトの長さ
static const uint32_t PCM_RESUME_FADE_IN_MS = 500;  // 再開のフェードインの長さ
static const uint32_t PCM_FADE_EMPTY_WAIT_MS = 50;  // フェードアウト中に音声が足りなくなったとき、続きを待つ上限
static const uint32_t PCM_FADE_FULL = 1u << 30;     // フェードの位置の最大（等倍）。0 が無音
static const uint32_t PCM_SWITCH_FADE_WAIT_MS = PCM_PAUSE_FADE_OUT_MS + 200;  // 切り替えのフェードアウトを待つ上限
static const int32_t PCM_SOUND_LEVEL = 8 << 16;     // 切り替え後は、これを超える音（16bit で ±8）が来てからフェードインする
static const int32_t PCM_SILENCE_LEVEL = 16 << 16;  // これを超える音（16bit で ±16）が無ければ、無音（自動スリープの判定）

// スリープの前は、音量を下げながら出し終えて（フェードアウト）無音を送り続け、最後にI2Sを止める
static const uint32_t PCM_FADE_MS = 60;           // 短いフェードアウトの長さ（スリープの前）
static const int PCM_SILENCE_BLOCKS = 8;          // DMAの中身（240フレーム×6個）がすべて無音になるまで送る回数
static const uint32_t PCM_SHUTDOWN_WAIT_MS = 500; // 出力タスクの処理を待つ上限

static int32_t* pcmRing = nullptr;
static std::atomic<uint32_t> pcmHead{0};        // 書き込んだフレーム数
static std::atomic<uint32_t> pcmTail{0};        // 出力したフレーム数
static std::atomic<bool> pcmFlushRequest{false};
static std::atomic<bool> pcmFlushKeepFade{false};  // 捨てるときに、フェードの状態を変えない
static std::atomic<bool> pcmFlushFadeIn{false};    // 捨てた後は、音が出始めたところからフェードインする
static std::atomic<bool> pcmSwitchFade{false};  // 切り替えのフェードアウトの依頼（音声を捨てると取り消す）
static unsigned long pcmSwitchFadeMs = 0;       // その依頼をした時刻（再生タスクだけが使う）
static bool pcmFadeInWait = false;              // 音が来るのを待ってからフェードインする（出力タスクだけが使う）
static std::atomic<bool> pcmFadedOut{false};    // フェードアウトし終えて、出力を止めている
static uint32_t pcmFadePos = PCM_FADE_FULL;     // フェードの位置（出力タスクだけが使う）
static std::atomic<bool> pcmPrime{false};       // 次の出し始めは、多めにためる
static volatile uint32_t pcmRate = 44100;       // リングの中身のサンプリング周波数（空のときだけ変更する）
static volatile bool pcmOutputFailed = false;
static volatile uint32_t pcmUnderruns = 0;      // 出力する音声が足りなくなった回数（途切れの目安）
static std::atomic<bool> pcmMuteRequest{false};  // スリープの前の消音の依頼（元には戻らない）
static std::atomic<bool> pcmMuted{false};        // フェードアウトして、無音になった
static std::atomic<bool> pcmStopRequest{false};  // I2Sの停止の依頼
static std::atomic<bool> pcmStopped{false};      // I2Sを止めた
static bool pcmTaskRunning = false;              // 出力タスクを起動した
static bool pcmI2sStarted = false;               // I2Sを開始した（出力タスクだけが使う）

static uint32_t audioOutUsed() { return pcmHead.load() - pcmTail.load(); }
static uint32_t audioOutFree() { return PCM_RING_FRAMES - audioOutUsed(); }
static bool audioOutDrained() { return audioOutUsed() == 0; }

// 一時停止して、フェードアウトし終えた（それまでは、出力する音声を書き込み続ける）
static bool audioOutPauseDone() { return playerPaused && pcmFadedOut; }

// たまっている音声を捨てる（曲の切り替えなど）。次の音声は、再生中ならそのままの音量で、一時停止中なら再開時にフェードインする。
// keepFade が true なら、フェードの状態は変えない。
// fadeIn が true なら、再生中でも次の音声はフェードインする（無音が続く間は始めない。始める前にもう一度捨てても、取り消さない）
static void audioOutFlush(bool keepFade = false, bool fadeIn = false) {
  pcmFlushKeepFade = keepFade;
  pcmFlushFadeIn = fadeIn;
  pcmFlushRequest = true;
  while (pcmFlushRequest) delay(1);
}

// 切り替えのフェードアウトを始める。audioOutSwitchFadeDone() が true になったら、audioOutFlush() を呼ぶこと
// （下げ終わるまでは、出力する音声を書き込み続ける）
static void audioOutSwitchFade() {
  pcmSwitchFadeMs = millis();
  pcmSwitchFade = true;
}
static bool audioOutSwitchFadeDone() { return pcmFadedOut || millis() - pcmSwitchFadeMs >= PCM_SWITCH_FADE_WAIT_MS; }

// 次の出し始めは、多めにためる（バッファが空のときに呼ぶ。1回出し始めると元に戻る）
static void audioOutPrime() { pcmPrime = true; }

// サンプリング周波数を指定する。変わるときは、たまっている音声を出し終えてから切り替える。中断されたら false
static bool audioOutSetRate(uint32_t rate, bool (*aborted)()) {
  if (rate == pcmRate) return true;
  while (!audioOutDrained()) {
    if (aborted()) return false;
    delay(2);
  }
  pcmRate = rate;
  return true;
}

// デコードした音声（16/24/32bit、1ch以上。24bitは3バイト詰め）をリングに書き込む。
// 空きが無ければ待つ。中断されたら false
static bool audioOutPush(const uint8_t* pcm, uint32_t frames, int bits, int channels, bool (*aborted)()) {
  const int bytes = bits / 8;
  const int step = bytes * channels;
  const int right = channels > 1 ? bytes : 0;  // モノラルは左右とも同じ音。3ch以上は先頭の2chを使う
  while (frames > 0) {
    uint32_t space = audioOutFree();
    if (space == 0) {
      if (aborted()) return false;
      delay(2);
      continue;
    }
    const uint32_t head = pcmHead.load();
    const uint32_t n = min(frames, space);
    for (uint32_t i = 0; i < n; i++, pcm += step) {
      int32_t* dst = pcmRing + ((head + i) & (PCM_RING_FRAMES - 1)) * 2;
      if (bytes == 2) {
        dst[0] = (int32_t)((uint32_t)*(const uint16_t*)pcm << 16);
        dst[1] = (int32_t)((uint32_t)*(const uint16_t*)(pcm + right) << 16);
      } else {
        for (int ch = 0; ch < 2; ch++) {
          const uint8_t* s = pcm + (ch ? right : 0);
          uint32_t v = ((uint32_t)s[0] << 8) | ((uint32_t)s[1] << 16) | ((uint32_t)s[2] << 24);
          if (bytes == 4) v = *(const uint32_t*)s;
          dst[ch] = (int32_t)v;
        }
      }
    }
    pcmHead.store(head + n);
    frames -= n;
  }
  return true;
}

// スリープの前に呼ぶ：フェードアウトして、無音になるまで待つ。この後は音を出さない
static void audioOutMute() {
  if (!pcmTaskRunning) return;
  pcmMuteRequest = true;
  const unsigned long startMs = millis();
  while (!pcmMuted && millis() - startMs < PCM_SHUTDOWN_WAIT_MS) delay(2);
}

// ディープスリープの直前に呼ぶ：I2Sを止めて、信号線を Low に固定する
static void audioOutStop() {
  if (!pcmTaskRunning) return;
  pcmStopRequest = true;
  pcmMuteRequest = true;
  const unsigned long startMs = millis();
  while (!pcmStopped && millis() - startMs < PCM_SHUTDOWN_WAIT_MS) delay(2);
}

// I2Sを（再）設定する（出力タスクから呼ぶ）
static bool audioOutStartI2s(uint32_t rate) {
  static uint32_t current = 0;
  if (pcmI2sStarted && rate == current) return true;
  bool ok;
  if (!pcmI2sStarted) {
    i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
    ok = i2s.begin(I2S_MODE_STD, rate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
  } else {
    delay(40);  // DMAに残っている音を出し終えてから切り替える
    ok = i2s.configureTX(rate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  }
  if (ok) {
    pcmI2sStarted = true;
    current = rate;
  } else {
    Serial.printf("I2S setup failed (rate %u)\n", (unsigned)rate);
  }
  return ok;
}

// 音量（2乗カーブ）を、65536（2^16）を等倍とする倍率にする。音量 100 が等倍、0 だけが 0（無音）。
// 小さい音量（1〜6）でも 0 にならないよう、16ビットの小数で持つ。
// 使うときは、サンプル（32ビット）× 倍率（最大 2^16）を int64 で計算して 16 ビット右にずらす（2^47 なので溢れない）
static const int AUDIO_GAIN_SHIFT = 16;
static int32_t audioOutGain() {
  const int vol = min((int)playerVolume, 100);
  return (vol * vol * (1 << AUDIO_GAIN_SHIFT)) / 10000;  // 最大 100*100*65536 = 655,360,000（int32 に収まる）
}

// フェードの位置を、2^30 を等倍とする倍率にする。
// 耳には音量が一定の調子で変わるように聞こえるよう、音量の設定と同じ2乗カーブにする
static int64_t audioOutFadeGain(uint32_t pos) {
  const int64_t p = pos >> 15;
  return p * p;
}

// フレーム（左右1組）に、無音とみなせない大きさの音がある
static bool audioOutHasSound(const int32_t* frame) {
  for (int ch = 0; ch < 2; ch++) {
    if (frame[ch] > PCM_SOUND_LEVEL || frame[ch] < -PCM_SOUND_LEVEL) return true;
  }
  return false;
}

// スリープの前のフェードアウト（出力タスクから呼ぶ）：続きの音声を、いまの音量から直線で 0 まで下げながら出す。
// out は PCM_OUT_FRAMES フレーム分の作業領域
static void audioOutFadeOut(int32_t* out) {
  const uint32_t rate = pcmRate;
  const uint32_t total = min(audioOutUsed(), (uint32_t)(rate * PCM_FADE_MS / 1000));
  if (total == 0 || !audioOutStartI2s(rate)) return;
  const int32_t gain = audioOutGain();
  const int64_t fade = audioOutFadeGain(pcmFadePos);  // 一時停止のフェードの途中なら、その音量から下げる
  uint32_t tail = pcmTail.load();
  for (uint32_t done = 0; done < total;) {
    const int n = (int)min(total - done, (uint32_t)PCM_OUT_FRAMES);
    for (int i = 0; i < n; i++, done++, tail++) {
      const int32_t* src = pcmRing + (tail & (PCM_RING_FRAMES - 1)) * 2;
      for (int ch = 0; ch < 2; ch++) {
        const int64_t v = ((((int64_t)src[ch] * gain) >> AUDIO_GAIN_SHIFT) * fade) >> 30;
        out[2 * i + ch] = (int32_t)(v * (int64_t)(total - 1 - done) / (int64_t)total);
      }
    }
    i2s.write((const uint8_t*)out, n * 2 * sizeof(int32_t));
  }
  pcmTail.store(tail);
}

// スリープの前の処理（出力タスクから呼ぶ。戻らない）。fading は、直前まで音声を出していたとき true。
// out は PCM_OUT_FRAMES フレーム分の作業領域
static void audioOutShutdown(bool fading, int32_t* out) {
  const size_t blockBytes = PCM_OUT_FRAMES * 2 * sizeof(int32_t);
  if (fading) audioOutFadeOut(out);

  // 停止を依頼されるまで、無音を送り続ける
  memset(out, 0, blockBytes);
  int blocks = 0;
  while (!pcmMuted || !pcmStopRequest) {
    if (pcmFlushRequest) {  // 再生タスクが止まるときに完了を待つので、応じる
      pcmTail.store(pcmHead.load());
      pcmFlushRequest = false;
    }
    if (pcmI2sStarted) i2s.write((const uint8_t*)out, blockBytes);  // DMAが空くまで待つ
    else delay(2);
    if (!pcmMuted && (!pcmI2sStarted || ++blocks >= PCM_SILENCE_BLOCKS)) pcmMuted = true;
  }

  // I2Sを止めて、信号線を Low にする。ディープスリープ中も Low のままになるように固定する
  if (pcmI2sStarted) i2s.end();
  for (int pin : { I2S_DOUT_PIN, I2S_BCLK_PIN, I2S_LRCK_PIN }) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    gpio_hold_en((gpio_num_t)pin);
  }
  pcmStopped = true;
  vTaskSuspend(nullptr);
}

// 出力タスク
static void audioOutTask(void*) {
  static int32_t out[PCM_OUT_FRAMES * 2];
  static int16_t wave[PCM_OUT_FRAMES * 2];
  bool feeding = false;  // 直前まで音声を出していた
  unsigned long waitStart = 0;  // 出し始めの待ちを始めた時刻（0: 待っていない）
  unsigned long emptyStart = 0;  // フェードアウト中に音声が足りなくなった時刻（0: 足りている）
  for (;;) {
    if (pcmFlushRequest) {
      pcmTail.store(pcmHead.load());
      pcmSwitchFade = false;
      if (!pcmFlushKeepFade) {  // 一時停止中なら、再開するときにフェードインする。再生中なら、次の曲はすぐ元の音量
        if (pcmFlushFadeIn) pcmFadeInWait = true;  // 入力の切り替えは、再生中でもフェードインする
        const bool paused = playerPaused;
        pcmFadePos = paused || pcmFadeInWait ? 0 : PCM_FADE_FULL;
        pcmFadedOut = paused;
      }
      pcmFlushRequest = false;
      feeding = false;  // 捨てた後は、途切れと数えずに、少したまってから出す
    }
    if (pcmMuteRequest) audioOutShutdown(feeding, out);  // スリープの前（戻らない）
    const uint32_t used = audioOutUsed();
    const bool stopping = playerPaused || pcmSwitchFade;  // フェードアウトして止める
    if (stopping && !feeding) pcmFadePos = 0;     // 音を出していなければ、下げる必要は無い
    pcmFadedOut = stopping && pcmFadePos == 0;
    if (pcmFadedOut) {  // 何も送らなければ、DMAは無音になる
      feeding = false;
      waitStart = 0;
      emptyStart = 0;
      delay(2);
      continue;
    }
    if (used == 0) {
      if (stopping) {  // フェードアウトの途中は、続きを少し待つ。来なければ、そこで終える
        if (!emptyStart) emptyStart = millis() | 1;
        else if (millis() - emptyStart >= PCM_FADE_EMPTY_WAIT_MS) feeding = false;
      } else {
        if (feeding) pcmUnderruns = pcmUnderruns + 1;
        feeding = false;
      }
      waitStart = 0;
      delay(2);
      continue;
    }
    emptyStart = 0;
    if (!feeding) {
      const bool prime = pcmPrime;
      const uint32_t need = prime ? min((uint32_t)(pcmRate * PCM_PRIME_MS / 1000), PCM_RING_FRAMES / 2) : PCM_START_FRAMES;
      if (used < need) {
        if (!waitStart) waitStart = millis() | 1;
        if (millis() - waitStart < (prime ? PCM_PRIME_WAIT_MS : PCM_START_WAIT_MS)) {
          delay(2);
          continue;
        }
      }
      pcmPrime = false;
    }
    waitStart = 0;
    const uint32_t tail = pcmTail.load();
    const uint32_t pos = tail & (PCM_RING_FRAMES - 1);
    int n = (int)min(min(used, (uint32_t)PCM_OUT_FRAMES), PCM_RING_FRAMES - pos);
    const uint32_t rate = pcmRate;
    // 1フレームあたりのフェードの変化量。途中で操作が変わると、いまの位置から折り返す
    const uint32_t fadeMs = stopping ? PCM_PAUSE_FADE_OUT_MS : PCM_RESUME_FADE_IN_MS;
    const uint32_t fadeStep = PCM_FADE_FULL / (rate * fadeMs / 1000);
    // 下げ終わる位置より後は消費しない（再開するときは、その続きから）
    if (stopping) n = (int)min((uint32_t)n, (pcmFadePos + fadeStep - 1) / fadeStep);
    if (!audioOutStartI2s(rate)) {
      pcmOutputFailed = true;
      pcmTail.store(tail + n);
      delay(10);
      continue;
    }
    pcmOutputFailed = false;
    feeding = true;
    memcpy(out, pcmRing + pos * 2, n * 2 * sizeof(int32_t));

    // 画面のスペクトラム用（音量を下げても表示が小さくならないよう、音量とフェードの適用前に渡す）。
    // 48kHzを超える場合は1つおきに間引いて、帯域の分け方をそろえる
    const int skip = rate > 48000 ? 2 : 1;
    int count = 0;
    for (int i = 0; i < n; i += skip, count++) {
      wave[2 * count] = (int16_t)(out[2 * i] >> 16);
      wave[2 * count + 1] = (int16_t)(out[2 * i + 1] >> 16);
    }
    spectrumFeed(wave, count, 2, rate / skip);

    const int32_t gain = audioOutGain();
    // 音を出していれば、自動スリープの時間を数え直す。大きさは音量を適用する前で調べる（小さい音量でも、
    // 曲が流れていれば寝ない）。音量が 1 以上なら音が出ている扱い（0 のときだけ無音）
    for (int i = 0; gain > 0 && i < n * 2; i++) {
      if (out[i] > PCM_SILENCE_LEVEL || out[i] < -PCM_SILENCE_LEVEL) {
        activityNote();
        break;
      }
    }
    for (int i = 0; i < n * 2; i++) out[i] = (int32_t)(((int64_t)out[i] * gain) >> AUDIO_GAIN_SHIFT);
    if (stopping || pcmFadePos < PCM_FADE_FULL) {
      for (int i = 0; i < n; i++) {
        if (stopping) {
          pcmFadePos -= min(pcmFadePos, fadeStep);
        } else {
          if (pcmFadeInWait && audioOutHasSound(pcmRing + (pos + i) * 2)) pcmFadeInWait = false;
          if (!pcmFadeInWait) pcmFadePos += min(PCM_FADE_FULL - pcmFadePos, fadeStep);
        }
        const int64_t fade = audioOutFadeGain(pcmFadePos);
        out[2 * i] = (int32_t)((out[2 * i] * fade) >> 30);
        out[2 * i + 1] = (int32_t)((out[2 * i + 1] * fade) >> 30);
      }
    }
    i2s.write((const uint8_t*)out, n * 2 * sizeof(int32_t));
    pcmTail.store(tail + n);
  }
}

// バッファの確保と出力タスクの起動
static bool audioOutInit() {
  pcmRing = (int32_t*)heap_caps_malloc(PCM_RING_FRAMES * 2 * sizeof(int32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pcmRing) return false;
  // スリープ中に固定した信号線を解除する（解除の瞬間も Low のままになるように、先に出力を設定する）
  for (int pin : { I2S_DOUT_PIN, I2S_BCLK_PIN, I2S_LRCK_PIN }) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    gpio_hold_dis((gpio_num_t)pin);
  }
  // 再生タスク（優先度5）より高くして、出力が途切れないようにする
  pcmTaskRunning = xTaskCreatePinnedToCore(audioOutTask, "audio", 4096, nullptr, 6, nullptr, 1) == pdPASS;
  return pcmTaskRunning;
}

#endif  // AUDIO_OUT_H
