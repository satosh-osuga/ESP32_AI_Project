// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WAVE_H
#define WAVE_H

// 時間軸、測定データの振り分け、トリガー、周波数（親と子で共通。Arduino に依存しない）

#include <math.h>
#include <stdint.h>
#include <algorithm>
#include <vector>

const int CHANNELS = 2;
const int POINTS = 500;                // 1画面の点数（1チャンネル当たり）
const int POINTS_PER_DIV = 50;
const int TRIGGER_POINT = 100;         // トリガー点を置く位置（左から2マス目）
const int CAPTURE_POINTS = 2 * POINTS; // トリガーを探すために測る最大の点数

const uint32_t ADC_MIN_HZ = 20000;     // 連続変換の下限（soc_caps.h）
const uint32_t ADC_MAX_HZ = 2000000;   // 同じく上限。全チャンネルの合計

struct Timebase {
  const char* name;
  uint32_t pointNs;  // 1点の時間（設定値）
};

const Timebase TIMEBASES[] = {
  { "25us", 500 },    { "50us", 1000 },   { "100us", 2000 },  { "200us", 4000 },   { "500us", 10000 },  { "1ms", 20000 },
  { "2ms", 40000 },   { "5ms", 100000 },  { "10ms", 200000 }, { "20ms", 400000 },  { "50ms", 1000000 },
};
const int TIMEBASE_COUNT = sizeof(TIMEBASES) / sizeof(TIMEBASES[0]);
const int TIMEBASE_DEFAULT = 3;

// 2チャンネルでは間に合わない時間軸は、CH1 だけを測る
static int channelsOf(const Timebase& t) {
  return 1000000000 / t.pointNs * CHANNELS <= ADC_MAX_HZ ? CHANNELS : 1;
}

// 下限を下回る時間軸は、この倍率だけ速く測って間引く
static int decimationOf(const Timebase& t) {
  const uint32_t hz = 1000000000 / t.pointNs * channelsOf(t);
  return hz >= ADC_MIN_HZ ? 1 : (ADC_MIN_HZ + hz - 1) / hz;
}

// ---------- 測定データの振り分け ----------
struct Capture {
  uint16_t mv[CHANNELS][CAPTURE_POINTS];
  int count[CHANNELS];
  int skip[CHANNELS];  // 次の1点までに間引く数
};

// 値の上位4ビットのチャンネル番号で振り分ける（ids は CH1、CH2 の番号）。CH2 は CH1 より半サンプル分遅れるが、補正しない
// 初代 ESP32 の DMA は、2サンプルごとに順番が入れ替わるので、i ^ 1 で戻す。n は偶数にする
static void waveDemux(Capture& c, const uint16_t* raw, int n, const uint8_t* ids, int channels, int decimation,
                      const uint16_t* millivolts) {
  for (int i = 0; i < n; i++) {
    const uint16_t value = raw[i ^ 1];
    for (int ch = 0; ch < channels; ch++) {
      if (value >> 12 != ids[ch] || c.count[ch] >= CAPTURE_POINTS) continue;
      if (c.skip[ch] > 0) {
        c.skip[ch]--;
        continue;
      }
      c.skip[ch] = decimation - 1;
      c.mv[ch][c.count[ch]++] = millivolts[value & 0xFFF];
    }
  }
}

// ---------- トリガーと周波数 ----------
struct Range {
  int low, high;
};

static Range waveRange(const uint16_t* v, int n) {
  Range r = { v[0], v[0] };
  for (int i = 1; i < n; i++) {
    r.low = std::min<int>(r.low, v[i]);
    r.high = std::max<int>(r.high, v[i]);
  }
  return r;
}

// from 以降で、最初に立ち上がりで中間のレベルに達した点。無ければ -1
// ノイズで何度も数えないように、中間より振幅の 1/4 低いレベルを下回った後だけを数える
static int waveRising(const uint16_t* v, int n, int from, const Range& r) {
  const int level = (r.low + r.high + 1) / 2;
  const int armLevel = level - (r.high - r.low) / 4;
  bool armed = false;
  for (int i = from; i < n; i++) {
    if (v[i] < armLevel) {
      armed = true;
    } else if (armed && v[i] >= level) {
      return i;
    }
  }
  return -1;
}

// トリガー点が TRIGGER_POINT に来る、1画面の始まりの位置。見つからなければ -1
static int waveTriggerStart(const uint16_t* v, int n, float minSwing) {
  const Range r = waveRange(v, n);
  if (r.high - r.low < minSwing) return -1;
  int i = waveRising(v, n, 0, r);
  while (i >= 0 && i < TRIGGER_POINT) i = waveRising(v, n, i, r);
  return i >= 0 && i - TRIGGER_POINT + POINTS <= n ? i - TRIGGER_POINT : -1;
}

// 周波数（Hz）。立ち上がりが2回無い、または振幅が小さいときは 0
static float waveFrequency(const uint16_t* v, int n, uint32_t intervalNs, float minSwing) {
  const Range r = waveRange(v, n);
  if (r.high - r.low < minSwing) return 0;
  const int level = (r.low + r.high + 1) / 2;
  float first = 0, last = 0;
  int edges = 0;
  for (int i = waveRising(v, n, 0, r); i >= 0; i = waveRising(v, n, i, r)) {
    last = i - (float)(v[i] - level) / (v[i] - v[i - 1]);
    if (edges++ == 0) first = last;
  }
  return edges < 2 ? 0 : (edges - 1) * 1e9f / ((last - first) * intervalNs);
}

// ---------- 自己テスト ----------
static bool near1Percent(float value, float expected) {
  return value > expected * 0.99f && value < expected * 1.01f;
}

// トリガー点で、中間（1500mV）を下から上に通過しているか
static bool triggerTest(const std::vector<uint16_t>& v) {
  const int start = waveTriggerStart(v.data(), v.size(), 100);
  return start >= 0 && v[start + TRIGGER_POINT - 1] < 1500 + 60 && v[start + TRIGGER_POINT] >= 1500 - 60;
}

static bool waveTest() {
  const uint32_t interval = 4000;
  std::vector<uint16_t> sine(CAPTURE_POINTS), noisy(CAPTURE_POINTS), square(CAPTURE_POINTS), flat(CAPTURE_POINTS), edge(CAPTURE_POINTS);
  uint32_t random = 1;
  for (int i = 0; i < CAPTURE_POINTS; i++) {
    random = random * 1664525 + 1013904223;
    const int noise = (int)(random >> 16) % 121 - 60;
    sine[i] = 1500 + 1000 * sinf(2 * (float)M_PI * i / 230.5f);
    noisy[i] = 1500 + noise + 1000 * sinf(2 * (float)M_PI * i / 50);
    square[i] = (i + 30) % 125 < 40 ? 2500 : 500;
    flat[i] = 1500 + noise / 2;
    edge[i] = i < 300 ? 500 : 2500;
  }
  if (!triggerTest(sine) || !triggerTest(noisy) || !triggerTest(square)) return false;
  if (!near1Percent(waveFrequency(sine.data(), POINTS, interval, 100), 1e9f / interval / 230.5f)) return false;
  if (!near1Percent(waveFrequency(noisy.data(), POINTS, interval, 100), 5000)) return false;
  if (!near1Percent(waveFrequency(square.data(), POINTS, interval, 100), 2000)) return false;

  // 平らな線は対象外。立ち上がりが1回なら、トリガーだけ
  if (waveTriggerStart(flat.data(), CAPTURE_POINTS, 100) != -1 || waveFrequency(flat.data(), POINTS, interval, 100) != 0) return false;
  if (waveTriggerStart(edge.data(), CAPTURE_POINTS, 100) != 200 || waveFrequency(edge.data(), POINTS, interval, 100) != 0) return false;
  if (waveTriggerStart(edge.data(), 600, 100) != -1) return false;  // 右側の点が足りない

  // 振り分け：CH1（番号6）と CH2（番号7）が交互で、途中に CH1 の重複と、知らない番号が混ざる
  std::vector<uint16_t> table(4096);
  for (int i = 0; i < 4096; i++) table[i] = i;
  const uint8_t ids[CHANNELS] = { 6, 7 };
  const uint16_t raw[] = { 0x7065, 0x6001, 0x7066, 0x6002, 0x6004, 0x6003, 0x7067, 0x0FFF, 0x7068, 0x6005 };
  std::vector<Capture> c(2);
  waveDemux(c[0], raw, 10, ids, 2, 1, table.data());
  if (c[0].count[0] != 5 || c[0].count[1] != 4) return false;
  for (int i = 0; i < 5; i++) {
    if (c[0].mv[0][i] != i + 1 || (i < 4 && c[0].mv[1][i] != i + 101)) return false;
  }
  waveDemux(c[1], raw, 10, ids, 1, 2, table.data());  // CH1 だけを、半分に間引く
  if (c[1].count[0] != 3 || c[1].count[1] != 0 || c[1].mv[0][1] != 3 || c[1].mv[0][2] != 5) return false;

  // 時間軸：どれも、連続変換の範囲に収まる
  for (const Timebase& t : TIMEBASES) {
    const uint32_t hz = 1000000000 / t.pointNs * channelsOf(t) * decimationOf(t);
    if (hz < ADC_MIN_HZ || hz > ADC_MAX_HZ) return false;
  }
  return channelsOf(TIMEBASES[0]) == 1 && channelsOf(TIMEBASES[1]) == CHANNELS;
}

#endif  // WAVE_H
