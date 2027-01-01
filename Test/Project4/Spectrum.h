// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SPECTRUM_H
#define SPECTRUM_H

// 再生中の音声を3つの帯域（低・中・高）に分けた強さ（LEDの色用）と、左右の大きさ（OLEDのレベルバー用）を求める。
// 音声の出力タスクは spectrumFeed() で波形のコピーと2乗の加算をするだけで、FFTは LED のタスクが spectrumBands() で行う。
// FFT は Project9 の Spectrum.h と同じ（1024点、ハン窓）。FFT の波形は、左右を平均してモノラルにする。

#include <Arduino.h>
#include <math.h>

const int SPECTRUM_FFT_SIZE = 1024;
const int SPECTRUM_BANDS = 3;                  // 低・中・高（赤・緑・青に対応）
const float SPECTRUM_EDGES_HZ[SPECTRUM_BANDS + 1] = { 20.0f, 250.0f, 2500.0f, 16000.0f };
// 音楽は高音ほど弱いので、帯域ごとに持ち上げて、3つの色が同じくらい出るようにする
const float SPECTRUM_BAND_GAIN_DB[SPECTRUM_BANDS] = { 0.0f, 8.0f, 16.0f };
const float SPECTRUM_FLOOR_DB = -75.0f;        // この大きさ以下は 0
const float SPECTRUM_TOP_DB = -25.0f;          // この大きさ以上は 1

const int SPECTRUM_WEB_BARS = 20;              // Web 画面のバーの数（対数周波数軸）
const float SPECTRUM_WEB_MIN_HZ = 200.0f;      // これ未満は表示しない
const float SPECTRUM_WEB_MAX_HZ = 16000.0f;
// Web 用の割り当て（LED 用の SPECTRUM_FLOOR_DB / TOP_DB とは別）。起動時に spectrumWebSetRange で LedConfig.txt の値にする
static float spectrumWebFloorDb = -70.0f;
static float spectrumWebTopDb = -15.0f;
static float spectrumWebTiltDb = 3.0f;
static void spectrumWebSetRange(float floorDb, float topDb, float tiltDb) {
  spectrumWebFloorDb = floorDb;
  spectrumWebTopDb = topDb;
  spectrumWebTiltDb = tiltDb;
}
static uint8_t spectrumWebBars[SPECTRUM_WEB_BARS];  // 最新のバー（0〜255）。spectrumMuxで保護

static portMUX_TYPE spectrumMux = portMUX_INITIALIZER_UNLOCKED;
static int16_t spectrumRing[SPECTRUM_FFT_SIZE];  // 直近の波形（リング）。spectrumMuxで保護
static uint32_t spectrumPos = 0;                 // 次に書く位置。spectrumMuxで保護
static uint32_t spectrumRate = 0;                // spectrumMuxで保護
static uint32_t spectrumSerial = 0;              // spectrumMuxで保護。波形が更新されるたびに増える
static uint64_t spectrumSquares[2] = {};         // 前回 spectrumLevelsRead() で読んだ後の、左右の2乗の合計。spectrumMuxで保護
static uint32_t spectrumSquareCount = 0;         // 同じ期間のサンプル数（左右1組で1）。spectrumMuxで保護

// 出力タスクから呼ぶ：音量を適用する前の波形（32bit・ステレオ）を渡す。
// skip が 2 のときは1つおきに間引く（48kHzを超える場合。帯域の分け方をそろえるため）。rate は間引いた後の値
static void spectrumFeed(const int32_t* frames, int count, int skip, uint32_t rate) {
  portENTER_CRITICAL(&spectrumMux);
  uint32_t pos = spectrumPos;
  uint64_t squaresL = 0, squaresR = 0;
  for (int i = 0; i < count; i += skip) {
    const int32_t l = frames[2 * i] >> 16, r = frames[2 * i + 1] >> 16;
    spectrumRing[pos] = (int16_t)((l + r) / 2);
    squaresL += (uint32_t)(l * l);
    squaresR += (uint32_t)(r * r);
    pos = (pos + 1) & (SPECTRUM_FFT_SIZE - 1);
    spectrumSquareCount++;
  }
  spectrumPos = pos;
  spectrumSquares[0] += squaresL;
  spectrumSquares[1] += squaresR;
  spectrumRate = rate;
  spectrumSerial++;
  portEXIT_CRITICAL(&spectrumMux);
}

static float spectrumWindow[SPECTRUM_FFT_SIZE];
static float spectrumData[SPECTRUM_FFT_SIZE * 2];  // 実部・虚部の順
static float spectrumCos[SPECTRUM_FFT_SIZE / 2];
static float spectrumSin[SPECTRUM_FFT_SIZE / 2];
static uint16_t spectrumReverse[SPECTRUM_FFT_SIZE];  // ビット反転の対応表
static int16_t spectrumCopy[SPECTRUM_FFT_SIZE];      // 解析する波形（古い順。LEDのタスクだけが使う）

static void spectrumInit() {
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

// spectrumData（FFT済み）を、200Hz〜16kHz の対数軸 SPECTRUM_WEB_BARS 本にまとめて spectrumWebBars に入れる。
// 各バーは帯域内の最大ビンの dBFS を spectrumWebFloorDb〜spectrumWebTopDb（初期値 -70〜-15dB）で 0〜255 にする。高域は 100Hz から spectrumWebTiltDb（dB/oct）持ち上げる
// 境界（ビン番号）は、レートが変わったときだけ作り直す。バー i はビン [edge[i], edge[i+1])
static void spectrumWebUpdate(float binHz, float nyquist, float reference) {
  static float edgeRate = 0.0f;
  static int edge[SPECTRUM_WEB_BARS + 1];
  if (edgeRate != binHz) {
    edgeRate = binHz;
    // SPECTRUM_WEB_MIN_HZ〜16kHz の対数等分（切り捨て、前の境界+1ビン以上）。下端は最寄りのビン
    edge[0] = max(1, (int)lroundf(SPECTRUM_WEB_MIN_HZ / binHz));
    for (int i = 0; i < SPECTRUM_WEB_BARS; i++) {
      const float f1 = SPECTRUM_WEB_MIN_HZ * powf(SPECTRUM_WEB_MAX_HZ / SPECTRUM_WEB_MIN_HZ, (float)(i + 1) / SPECTRUM_WEB_BARS);
      edge[i + 1] = max(edge[i] + 1, (int)(f1 / binHz));
    }
  }
  uint8_t bars[SPECTRUM_WEB_BARS];
  for (int i = 0; i < SPECTRUM_WEB_BARS; i++) {
    const int lo = edge[i];
    const int hi = min(edge[i + 1], SPECTRUM_FFT_SIZE / 2);
    const float f0 = lo * binHz, f1 = edge[i + 1] * binHz;
    if (f0 >= nyquist || lo >= hi) { bars[i] = 0; continue; }
    float peak = 0.0f;
    for (int k = lo; k < hi; k++) {
      const float re = spectrumData[2 * k], im = spectrumData[2 * k + 1];
      peak = max(peak, re * re + im * im);
    }
    const float tilt = spectrumWebTiltDb * max(0.0f, log2f(sqrtf(f0 * f1) / 100.0f));
    const float db = 10.0f * log10f(peak / (reference * reference) + 1e-12f) + tilt;
    bars[i] = (uint8_t)(constrain((db - spectrumWebFloorDb) / (spectrumWebTopDb - spectrumWebFloorDb), 0.0f, 1.0f) * 255.0f);
  }
  portENTER_CRITICAL(&spectrumMux);
  memcpy(spectrumWebBars, bars, SPECTRUM_WEB_BARS);
  portEXIT_CRITICAL(&spectrumMux);
}

// 直近の波形を解析して、3帯域の強さ（0〜1。dB を直線に割り当てる）を levels に入れる。
// 前回の呼び出しから新しい波形が無ければ false（levels は変えない）
// hueWeights（省略可）には、1で頭打ちにしない強さ（0〜2）を入れる。色相の重心計算用
static bool spectrumBands(float* levels, float* hueWeights = nullptr) {
  static uint32_t lastSerial = 0;
  uint32_t rate = 0;
  bool fresh = false;
  portENTER_CRITICAL(&spectrumMux);
  if (spectrumSerial != lastSerial) {
    lastSerial = spectrumSerial;
    const uint32_t pos = spectrumPos;  // 一番古いサンプルの位置
    memcpy(spectrumCopy, spectrumRing + pos, (SPECTRUM_FFT_SIZE - pos) * sizeof(int16_t));
    memcpy(spectrumCopy + (SPECTRUM_FFT_SIZE - pos), spectrumRing, pos * sizeof(int16_t));
    rate = spectrumRate;
    fresh = true;
  }
  portEXIT_CRITICAL(&spectrumMux);
  if (!fresh || rate == 0) return false;

  for (int i = 0; i < SPECTRUM_FFT_SIZE; i++) {
    spectrumData[2 * i] = spectrumCopy[i] / 32768.0f * spectrumWindow[i];
    spectrumData[2 * i + 1] = 0.0f;
  }
  spectrumFft();

  const float binHz = (float)rate / SPECTRUM_FFT_SIZE;
  const float nyquist = rate / 2.0f;
  const float reference = SPECTRUM_FFT_SIZE / 4.0f;  // 最大振幅の正弦波が 0dB になる値
  int first = max(1, (int)(SPECTRUM_EDGES_HZ[0] / binHz));
  for (int band = 0; band < SPECTRUM_BANDS; band++) {
    const float edge = min(SPECTRUM_EDGES_HZ[band + 1], nyquist);
    const int end = min(max(first + 1, (int)(edge / binHz)), SPECTRUM_FFT_SIZE / 2);
    float peak = 0.0f;
    for (int k = first; k < end; k++) {
      const float re = spectrumData[2 * k], im = spectrumData[2 * k + 1];
      peak = max(peak, re * re + im * im);
    }
    const float db = 10.0f * log10f(peak / (reference * reference) + 1e-12f) + SPECTRUM_BAND_GAIN_DB[band];
    const float raw = (db - SPECTRUM_FLOOR_DB) / (SPECTRUM_TOP_DB - SPECTRUM_FLOOR_DB);
    levels[band] = constrain(raw, 0.0f, 1.0f);
    if (hueWeights) hueWeights[band] = constrain(raw, 0.0f, 2.0f);  // 飽和させない（帯域どうしの差を残す）
    first = end;
  }
  spectrumWebUpdate(binHz, nyquist, reference);
  return true;
}

// Web 表示用：最新のバー（0〜255）を out にコピーする。spectrumBands() がまだ動いていなければ 0
static void spectrumWebRead(uint8_t* out) {
  portENTER_CRITICAL(&spectrumMux);
  memcpy(out, spectrumWebBars, SPECTRUM_WEB_BARS);
  portEXIT_CRITICAL(&spectrumMux);
}

// 前回の呼び出しから後の、左右の大きさ（実効値の dBFS。floorDb〜topDb を 0〜255 にする）を out（左、右の順）に入れる。
// 新しい波形が無ければ 0。出力の1回分（240フレーム）は 44.1kHz で 5.4ms、8kHz でも 30ms なので、再生中に 33ms ごとに読めば、ふつうは毎回ある
static void spectrumLevelsRead(uint8_t* out, float floorDb, float topDb) {
  uint64_t squares[2];
  portENTER_CRITICAL(&spectrumMux);
  memcpy(squares, spectrumSquares, sizeof(squares));
  const uint32_t count = spectrumSquareCount;
  memset(spectrumSquares, 0, sizeof(spectrumSquares));
  spectrumSquareCount = 0;
  portEXIT_CRITICAL(&spectrumMux);
  for (int ch = 0; ch < 2; ch++) {
    const float power = count ? (float)squares[ch] / count / (32768.0f * 32768.0f) : 0.0f;
    const float db = 10.0f * log10f(power + 1e-12f);
    out[ch] = (uint8_t)(constrain((db - floorDb) / (topDb - floorDb), 0.0f, 1.0f) * 255.0f);
  }
}

#endif  // SPECTRUM_H
