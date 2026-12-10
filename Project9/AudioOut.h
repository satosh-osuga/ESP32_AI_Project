// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef AUDIO_OUT_H
#define AUDIO_OUT_H

// 音声の出力。デコードした音声を外部RAMのリングバッファにため、専用タスクがI2S（32bit・ステレオ）へ送る。
// 出力で待っている間も再生タスクは受信を続けられるので、データ量の多い形式（96kHz/24bitのFLACなど）でも途切れにくい。
// 16/24/32bit の音声は、32bit の上位に詰めて出力する。
// 書き込むのは再生タスク、読み出すのは出力タスクだけ。Player.h の中（playerPaused、playerVolume の定義より後）で読み込む。

#include <atomic>

static const uint32_t PCM_RING_FRAMES = 65536;  // 左右1組を1フレームとする（512KB。96kHzで約0.7秒分）。2のべき乗にすること
static const int PCM_OUT_FRAMES = 240;          // 1回にI2Sへ送るフレーム数（DMAバッファ1個分）

// 出し始めは、少したまるまで待つ（デコードの出だしは間隔が空くことがあり、すぐ出すと一瞬途切れる）
static const uint32_t PCM_START_FRAMES = 4096;   // 44.1kHzで約0.09秒分
static const uint32_t PCM_START_WAIT_MS = 100;   // たまらなくても、この時間が過ぎたら出す（曲の終わりの短い残りなど）
// シークや曲の操作の直後は、受信とデコードの余裕が少ないので、多めにためてから出す（audioOutPrime で指定する）
static const uint32_t PCM_PRIME_MS = 300;        // ためる音声の長さ（リングの半分まで）
static const uint32_t PCM_PRIME_WAIT_MS = 800;   // たまらなくても、この時間が過ぎたら出す

static int32_t* pcmRing = nullptr;
static std::atomic<uint32_t> pcmHead{0};        // 書き込んだフレーム数
static std::atomic<uint32_t> pcmTail{0};        // 出力したフレーム数
static std::atomic<bool> pcmFlushRequest{false};
static std::atomic<bool> pcmPrime{false};       // 次の出し始めは、多めにためる
static volatile uint32_t pcmRate = 44100;       // リングの中身のサンプリング周波数（空のときだけ変更する）
static volatile bool pcmOutputFailed = false;
static volatile uint32_t pcmUnderruns = 0;      // 出力する音声が足りなくなった回数（途切れの目安）

static uint32_t audioOutUsed() { return pcmHead.load() - pcmTail.load(); }
static uint32_t audioOutFree() { return PCM_RING_FRAMES - audioOutUsed(); }
static bool audioOutDrained() { return audioOutUsed() == 0; }

// たまっている音声を捨てる（曲の切り替えなど）
static void audioOutFlush() {
  pcmFlushRequest = true;
  while (pcmFlushRequest) delay(1);
}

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

// I2Sを（再）設定する（出力タスクから呼ぶ）
static bool audioOutStartI2s(uint32_t rate) {
  static bool started = false;
  static uint32_t current = 0;
  if (started && rate == current) return true;
  bool ok;
  if (!started) {
    i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
    ok = i2s.begin(I2S_MODE_STD, rate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
  } else {
    delay(40);  // DMAに残っている音を出し終えてから切り替える
    ok = i2s.configureTX(rate, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  }
  if (ok) {
    started = true;
    current = rate;
  } else {
    Serial.printf("I2S setup failed (rate %u)\n", (unsigned)rate);
  }
  return ok;
}

// 出力タスク
static void audioOutTask(void*) {
  static int32_t out[PCM_OUT_FRAMES * 2];
  static int16_t wave[PCM_OUT_FRAMES * 2];
  bool feeding = false;  // 直前まで音声を出していた
  unsigned long waitStart = 0;  // 出し始めの待ちを始めた時刻（0: 待っていない）
  for (;;) {
    if (pcmFlushRequest) {
      pcmTail.store(pcmHead.load());
      pcmFlushRequest = false;
      feeding = false;  // 捨てた後は、途切れと数えずに、少したまってから出す
    }
    const uint32_t used = audioOutUsed();
    if (used == 0 || playerPaused) {  // 何も送らなければ、DMAは無音になる
      if (feeding && used == 0 && !playerPaused) pcmUnderruns = pcmUnderruns + 1;
      feeding = false;
      waitStart = 0;
      delay(2);
      continue;
    }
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
    const int n = (int)min(min(used, (uint32_t)PCM_OUT_FRAMES), PCM_RING_FRAMES - pos);
    const uint32_t rate = pcmRate;
    if (!audioOutStartI2s(rate)) {
      pcmOutputFailed = true;
      pcmTail.store(tail + n);
      delay(10);
      continue;
    }
    pcmOutputFailed = false;
    feeding = true;
    memcpy(out, pcmRing + pos * 2, n * 2 * sizeof(int32_t));

    // 画面のスペクトラム用（音量を下げても表示が小さくならないよう、適用前に渡す）。
    // 48kHzを超える場合は1つおきに間引いて、帯域の分け方をそろえる
    const int skip = rate > 48000 ? 2 : 1;
    int count = 0;
    for (int i = 0; i < n; i += skip, count++) {
      wave[2 * count] = (int16_t)(out[2 * i] >> 16);
      wave[2 * count + 1] = (int16_t)(out[2 * i + 1] >> 16);
    }
    spectrumFeed(wave, count, 2, rate / skip);

    // 音量（2乗カーブ）
    const int vol = playerVolume;
    const int32_t gain = (vol * vol * 256) / 10000;
    for (int i = 0; i < n * 2; i++) out[i] = (int32_t)(((int64_t)out[i] * gain) >> 8);
    i2s.write((const uint8_t*)out, n * 2 * sizeof(int32_t));
    pcmTail.store(tail + n);
  }
}

// バッファの確保と出力タスクの起動
static bool audioOutInit() {
  pcmRing = (int32_t*)heap_caps_malloc(PCM_RING_FRAMES * 2 * sizeof(int32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!pcmRing) return false;
  // 再生タスク（優先度5）より高くして、出力が途切れないようにする
  return xTaskCreatePinnedToCore(audioOutTask, "audio", 4096, nullptr, 6, nullptr, 1) == pdPASS;
}

#endif  // AUDIO_OUT_H
