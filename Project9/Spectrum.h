// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SPECTRUM_H
#define SPECTRUM_H

// 再生中の音声のスペクトラムを求める。
// 音声の出力タスクは spectrumFeed() で波形をコピーするだけで、FFTは描画タスクが spectrumCompute() で行う。

#include <Arduino.h>
#include <esp_timer.h>
#include <math.h>

const int SPECTRUM_FFT_SIZE = 1024;
const int SPECTRUM_BANDS = 12;
const int SPECTRUM_ARC_BANDS = 8;    // スクリーンセーバー用（左右をまとめて分ける）
const float SPECTRUM_MIN_HZ = 60.0f;
const float SPECTRUM_MAX_HZ = 16000.0f;
const float SPECTRUM_FLOOR_DB = -60.0f;  // バーの下端
const float SPECTRUM_TOP_DB = -6.0f;     // バーの上端
const float SPECTRUM_TILT_DB = 3.0f;     // 音楽は高音ほど弱いので、1kHzを基準に1オクターブごとに持ち上げる

const int SPECTRUM_CHANNELS = 2;                        // 0:左、1:右
const int SPECTRUM_BARS = SPECTRUM_CHANNELS * SPECTRUM_BANDS;  // 左のバー、右のバーの順

static portMUX_TYPE spectrumMux = portMUX_INITIALIZER_UNLOCKED;
static int16_t spectrumWave[SPECTRUM_CHANNELS][SPECTRUM_FFT_SIZE];  // 直近の波形。spectrumMuxで保護
static uint32_t spectrumRate = 0;                // spectrumMuxで保護
static uint32_t spectrumSerial = 0;              // spectrumMuxで保護。波形が更新されるたびに増える

// 出力タスクから呼ぶ：音量を適用する前の波形を渡す（モノラルは左右とも同じ波形）
void spectrumFeed(const int16_t* pcm, int samples, int channels, uint32_t rate) {
  int n = min(samples, SPECTRUM_FFT_SIZE);
  const int16_t* src = pcm + (samples - n) * channels;
  portENTER_CRITICAL(&spectrumMux);
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    int16_t* wave = spectrumWave[ch];
    if (n < SPECTRUM_FFT_SIZE) memmove(wave, wave + n, (SPECTRUM_FFT_SIZE - n) * sizeof(int16_t));
    int16_t* dst = wave + SPECTRUM_FFT_SIZE - n;
    for (int i = 0; i < n; i++) dst[i] = src[channels == 2 ? 2 * i + ch : i];
  }
  spectrumRate = rate;
  spectrumSerial++;
  portEXIT_CRITICAL(&spectrumMux);
}

static float spectrumWindow[SPECTRUM_FFT_SIZE];
static float spectrumData[SPECTRUM_FFT_SIZE * 2];  // 実部・虚部の順
static float spectrumCos[SPECTRUM_FFT_SIZE / 2];
static float spectrumSin[SPECTRUM_FFT_SIZE / 2];
static uint16_t spectrumReverse[SPECTRUM_FFT_SIZE];  // ビット反転の対応表

bool spectrumInit() {
  const int bits = 10;  // log2(SPECTRUM_FFT_SIZE)
  for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) {
    spectrumWindow[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (SPECTRUM_FFT_SIZE - 1));  // ハン窓
    int r = 0;
    for (int b = 0; b < bits; b++) r |= ((i >> b) & 1) << (bits - 1 - b);
    spectrumReverse[i] = r;
  }
  for (int k = 0; k < SPECTRUM_FFT_SIZE / 2; k++) {
    spectrumCos[k] = cosf(2.0f * (float)M_PI * k / SPECTRUM_FFT_SIZE);
    spectrumSin[k] = sinf(2.0f * (float)M_PI * k / SPECTRUM_FFT_SIZE);
  }
  return true;
}

// 基数2のFFT（spectrumData をその場で変換する。正規化なし）
static void spectrumFft() {
  float* d = spectrumData;
  for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) {
    int j = spectrumReverse[i];
    if (j > i) {
      std::swap(d[2 * i], d[2 * j]);
      std::swap(d[2 * i + 1], d[2 * j + 1]);
    }
  }
  for (int len = 2; len <= SPECTRUM_FFT_SIZE; len <<= 1) {
    int half = len / 2, step = SPECTRUM_FFT_SIZE / len;
    for (int i = 0; i < SPECTRUM_FFT_SIZE; i += len) {
      for (int k = 0; k < half; k++) {
        float wr = spectrumCos[k * step], wi = -spectrumSin[k * step];
        float* a = d + 2 * (i + k);
        float* b = d + 2 * (i + k + half);
        float tr = b[0] * wr - b[1] * wi;
        float ti = b[0] * wi + b[1] * wr;
        b[0] = a[0] - tr;
        b[1] = a[1] - ti;
        a[0] += tr;
        a[1] += ti;
      }
    }
  }
}

// 1チャンネル分の波形から、各帯域の大きさ（0〜1）を levels（bands個）に入れる
static void spectrumAnalyze(const int16_t* wave, uint32_t rate, float* levels, int bands) {
  for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) {
    spectrumData[2 * i] = wave[i] / 32768.0f * spectrumWindow[i];
    spectrumData[2 * i + 1] = 0.0f;
  }
  spectrumFft();

  // 帯域は対数で等分する。低音側は幅が1ビンより狭くなるので、1ビンずつ割り当てる
  const float binHz = (float)rate / SPECTRUM_FFT_SIZE;
  const float top = min(SPECTRUM_MAX_HZ, rate / 2.0f);
  const float ratio = powf(top / SPECTRUM_MIN_HZ, 1.0f / bands);
  const float reference = SPECTRUM_FFT_SIZE / 4.0f;  // 最大振幅の正弦波が 0dB になる値
  int first = max(1, (int)(SPECTRUM_MIN_HZ / binHz));
  float edge = SPECTRUM_MIN_HZ;
  for (int band = 0; band < bands; band++) {
    edge *= ratio;
    int end = max(first + 1, (int)(edge / binHz));
    float peak = 0.0f;
    for (int k = first; k < end && k < SPECTRUM_FFT_SIZE / 2; k++) {
      float re = spectrumData[2 * k], im = spectrumData[2 * k + 1];
      peak = max(peak, re * re + im * im);
    }
    float db = 10.0f * log10f(peak / (reference * reference) + 1e-12f);
    db += SPECTRUM_TILT_DB * log2f(edge / 1000.0f);
    levels[band] = constrain((db - SPECTRUM_FLOOR_DB) / (SPECTRUM_TOP_DB - SPECTRUM_FLOOR_DB), 0.0f, 1.0f);
    first = end;
  }
}

// 計算にかかった時間と回数。診断用に Diag.h が1秒ごとに集計して 0 に戻す（描画タスクだけが使う）。
// 計算の途中で、割り込みやほかのタスクに中断された時間も入る
static uint32_t spectrumBusyUs = 0;
static uint32_t spectrumRuns = 0;

static void spectrumAddTime(int64_t startUs) {
  spectrumBusyUs += (uint32_t)(esp_timer_get_time() - startUs);
  spectrumRuns++;
}

static int16_t spectrumCopy[SPECTRUM_CHANNELS][SPECTRUM_FFT_SIZE];  // 解析する波形（描画タスクだけが使う）

// 直近の波形を spectrumCopy に写す。前回の呼び出しから新しい波形が無ければ false
static bool spectrumTakeWave(uint32_t& rate) {
  static uint32_t lastSerial = 0;
  rate = 0;
  bool fresh = false;
  portENTER_CRITICAL(&spectrumMux);
  if (spectrumSerial != lastSerial) {
    lastSerial = spectrumSerial;
    memcpy(spectrumCopy, spectrumWave, sizeof(spectrumCopy));
    rate = spectrumRate;
    fresh = true;
  }
  portEXIT_CRITICAL(&spectrumMux);
  return fresh && rate != 0;
}

// 全バーの大きさ（0〜1）を levels（SPECTRUM_BARS個。左、右の順）に入れる。
// 前回の呼び出しから新しい波形が無ければ false
bool spectrumCompute(float* levels) {
  uint32_t rate;
  if (!spectrumTakeWave(rate)) return false;
  const int64_t startUs = esp_timer_get_time();
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    spectrumAnalyze(spectrumCopy[ch], rate, levels + ch * SPECTRUM_BANDS, SPECTRUM_BANDS);
  }
  spectrumAddTime(startUs);
  return true;
}

// 左右を平均した波形の、各帯域の大きさ（0〜1）を levels（SPECTRUM_ARC_BANDS個。低音から順）に入れる。
// FFTは1回で済む。前回の呼び出しから新しい波形が無ければ false
bool spectrumComputeArcs(float* levels) {
  uint32_t rate;
  if (!spectrumTakeWave(rate)) return false;
  const int64_t startUs = esp_timer_get_time();
  for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) spectrumCopy[0][i] = (spectrumCopy[0][i] + spectrumCopy[1][i]) / 2;
  spectrumAnalyze(spectrumCopy[0], rate, levels, SPECTRUM_ARC_BANDS);
  spectrumAddTime(startUs);
  return true;
}

// 左右の音量（実効値）を 0〜1（-40dBFS〜0dBFS）で levels（2個。左、右の順）に入れる（VUメーター用）。
// 前回の呼び出しから新しい波形が無ければ false
bool spectrumLevels(float* levels) {
  static int16_t wave[SPECTRUM_CHANNELS][SPECTRUM_FFT_SIZE];
  static uint32_t lastSerial = 0;
  bool fresh = false;
  portENTER_CRITICAL(&spectrumMux);
  if (spectrumSerial != lastSerial) {
    lastSerial = spectrumSerial;
    memcpy(wave, spectrumWave, sizeof(wave));
    fresh = true;
  }
  portEXIT_CRITICAL(&spectrumMux);
  if (!fresh) return false;

  const int64_t startUs = esp_timer_get_time();
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    float sum = 0.0f;
    for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) sum += (float)wave[ch][i] * wave[ch][i];
    float rms = sqrtf(sum / SPECTRUM_FFT_SIZE) / 32768.0f;
    float db = 20.0f * log10f(rms + 1e-9f);
    levels[ch] = constrain((db + 40.0f) / 40.0f, 0.0f, 1.0f);
  }
  spectrumAddTime(startUs);
  return true;
}

#endif  // SPECTRUM_H
