// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WORKER_H
#define WORKER_H

// 子（ESP32-WROOM-32）：親の要求を受けて、1画面分を測って返す。テスト信号も出す

#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_continuous.h>
#include "Settings.h"
#include "Link.h"

static const int DMA_SAMPLES = 512;       // DMA の1回分。250kHz で 2ms、20kHz で 26ms
static const int POOL_BYTES = 16384;      // 250kHz で 33ms 分。1画面分の計算をしている間、溜めておける大きさ
static const int WARMUP_SAMPLES = 256;    // 測り始めの不安定な分として捨てる数。偶数にする
static const uint32_t RATE_US = 20000;    // サンプル周波数の実測に使う時間。割り込みの遅れ（数十us）が 1% より十分小さくなる長さ
static const int CAPTURE_TRIES = 3;

static LinkParser parser;
static adc_continuous_handle_t adc = nullptr;
static uint8_t channelIds[CHANNELS];
static uint16_t millivolts[4096];         // ADC の値から mV への表。測定中に校正の計算をしないで済むように、起動時に作る
static Capture captured;
static Frame frame;

static int timebase = -1;                 // 今の設定。-1 なら未設定
static uint8_t channels = 0;              // 測るチャンネル
static uint32_t setHz = 0, realHz = 0;    // 全チャンネルの合計
static uint32_t intervalNs = 0;
static uint32_t captures = 0, retries = 0;

// 以下は割り込みで書く
static volatile bool overflowed = false;
static volatile uint32_t dmaFrames = 0, dmaSamples = 0;  // dmaSamples は、最初の1回分を含まない
static volatile uint32_t firstUs = 0, lastUs = 0;

static bool IRAM_ATTR onConvDone(adc_continuous_handle_t, const adc_continuous_evt_data_t* data, void*) {
  lastUs = micros();
  if (dmaFrames == 0) {
    firstUs = lastUs;
  } else {
    dmaSamples = dmaSamples + data->size / sizeof(uint16_t);
  }
  dmaFrames = dmaFrames + 1;
  return false;
}

static bool IRAM_ATTR onOverflow(adc_continuous_handle_t, const adc_continuous_evt_data_t*, void*) {
  overflowed = true;
  return false;
}

static bool adcStart() {
  overflowed = false;
  dmaFrames = 0;
  dmaSamples = 0;
  return adc_continuous_flush_pool(adc) == ESP_OK && adc_continuous_start(adc) == ESP_OK;
}

static bool adcInit() {
  for (int c = 0; c < CHANNELS; c++) {
    adc_unit_t unit;
    adc_channel_t channel;
    if (adc_continuous_io_to_channel(INPUT_PINS[c], &unit, &channel) != ESP_OK || unit != ADC_UNIT_1) return false;
    channelIds[c] = channel;
  }

  adc_cali_line_fitting_config_t cali = {};
  cali.unit_id = ADC_UNIT_1;
  cali.atten = ADC_ATTEN_DB_12;
  cali.bitwidth = ADC_BITWIDTH_12;
  cali.default_vref = 1100;  // チップに校正値が無いときだけ使われる
  adc_cali_handle_t handle;
  if (adc_cali_create_scheme_line_fitting(&cali, &handle) != ESP_OK) return false;
  for (int raw = 0; raw < 4096; raw++) {
    int mv = 0;
    if (adc_cali_raw_to_voltage(handle, raw, &mv) != ESP_OK) return false;
    millivolts[raw] = mv;
  }

  adc_continuous_handle_cfg_t config = {};
  config.max_store_buf_size = POOL_BYTES;
  config.conv_frame_size = DMA_SAMPLES * sizeof(uint16_t);
  adc_continuous_evt_cbs_t callbacks = {};
  callbacks.on_conv_done = onConvDone;
  callbacks.on_pool_ovf = onOverflow;
  return adc_continuous_new_handle(&config, &adc) == ESP_OK
         && adc_continuous_register_event_callbacks(adc, &callbacks, nullptr) == ESP_OK;
}

// 実際のサンプル周波数は設定値と違う場合があるので、DMA の完了の間隔から求める。データは使わないので、あふれてもよい
static bool measureRate() {
  if (!adcStart()) return false;
  const unsigned long startMs = millis();
  while ((dmaFrames < 3 || lastUs - firstUs < RATE_US) && millis() - startMs < 500) delay(1);
  adc_continuous_stop(adc);
  if (dmaFrames < 3) return false;

  const Timebase& t = TIMEBASES[timebase];
  const uint64_t ns = (uint64_t)(lastUs - firstUs) * 1000;
  realHz = 1000000000ULL * dmaSamples / ns;
  intervalNs = (ns * channelCount(channels) * decimationOf(t, channels) + dmaSamples / 2) / dmaSamples;
  return intervalNs > 0;
}

static bool setTimebase(int index, uint8_t newChannels) {
  if (index == timebase && newChannels == channels) return true;
  adc_digi_pattern_config_t pattern[CHANNELS] = {};
  adc_continuous_config_t config = {};
  for (int c = 0; c < CHANNELS; c++) {
    if (!hasChannel(newChannels, c)) continue;
    adc_digi_pattern_config_t& p = pattern[config.pattern_num++];
    p.atten = ADC_ATTEN_DB_12;
    p.channel = channelIds[c];
    p.unit = ADC_UNIT_1;
    p.bit_width = 12;
  }
  setHz = adcHz(TIMEBASES[index], newChannels);
  config.adc_pattern = pattern;
  config.sample_freq_hz = setHz;
  config.conv_mode = ADC_CONV_SINGLE_UNIT_1;

  timebase = index;
  channels = newChannels;
  if (adc_continuous_config(adc, &config) == ESP_OK && measureRate()) return true;
  timebase = -1;  // 次の要求で、設定からやり直す
  return false;
}

// トリガーが見つかるか、CAPTURE_POINTS に達するまで測って、frame に入れる
static bool collect() {
  static uint16_t raw[DMA_SAMPLES];
  const int decimation = decimationOf(TIMEBASES[timebase], channels);
  const int first = firstChannel(channels);
  const unsigned long limitMs = (uint64_t)intervalNs * CAPTURE_POINTS / 1000000 * 3 / 2 + 200;
  const unsigned long startMs = millis();
  int discard = WARMUP_SAMPLES;
  for (int c = 0; c < CHANNELS; c++) captured.count[c] = captured.skip[c] = 0;

  while (millis() - startMs < limitMs) {
    uint32_t bytes = 0;
    if (adc_continuous_read(adc, (uint8_t*)raw, sizeof(raw), &bytes, 50) != ESP_OK) continue;
    if (overflowed) return false;
    const int n = bytes / sizeof(uint16_t);
    const int skip = min(discard, n);
    discard -= skip;
    waveDemux(captured, raw + skip, n - skip, channelIds, channels, decimation, millivolts);

    const int count = channels == CHANNELS_BOTH ? min(captured.count[0], captured.count[1]) : captured.count[first];
    if (count < POINTS) continue;
    const int trigger = waveTrigger(captured.mv[first], count, MIN_SWING_MV * INPUT_GAIN[first], frame.triggerFraction);
    if (trigger < 0 && count < CAPTURE_POINTS) continue;

    frame.triggered = trigger >= 0;
    const int start = frame.triggered ? trigger - TRIGGER_POINT : 0;
    for (int c = 0; c < CHANNELS; c++) {
      if (hasChannel(channels, c)) {
        memcpy(frame.mv[c], captured.mv[c] + start, sizeof(frame.mv[c]));
      } else {
        memset(frame.mv[c], 0, sizeof(frame.mv[c]));
      }
    }
    return true;
  }
  return false;
}

static void answer(const Request& request) {
  if (request.timebase >= TIMEBASE_COUNT || request.channels == 0 || request.channels > CHANNELS_BOTH) return;
  if (!setTimebase(request.timebase, request.channels)) return;
  for (int i = 0; i < CAPTURE_TRIES; i++) {
    if (!adcStart()) return;
    const bool ok = collect();
    adc_continuous_stop(adc);
    if (ok) {
      captures++;
      frame.seq = request.seq;
      frame.timebase = timebase;
      frame.channels = channels;
      frame.intervalNs = intervalNs;
      linkSend(Serial2, LINK_FRAME, &frame);
      return;
    }
    retries++;
  }
}

static void roleSetup() {
  // 周波数が違うので、LEDC のタイマーは別々に割り当てられる
  const bool signals = ledcAttach(TEST1_PIN, 1000, 10) && ledcAttach(TEST2_PIN, 2000, 10);
  ledcWrite(TEST1_PIN, 512);
  ledcWrite(TEST2_PIN, 256);
  if (!signals || !adcInit()) {
    Serial.println("ADC or test signal init failed");
    while (true) delay(1000);
  }
  linkBegin(Serial2, LINK_RX_PIN, LINK_TX_PIN);
  Serial.printf("Worker ready, free heap=%u\n", (unsigned)ESP.getFreeHeap());
}

static void roleLoop() {
  // 測定中に要求が溜まったら、最後の1つだけに答える
  Request request;
  bool requested = false;
  while (linkPoll(Serial2, parser)) {
    if (parser.buf[2] == LINK_PING) {
      linkSend(Serial2, LINK_PONG);
    } else if (parser.buf[2] == LINK_REQUEST) {
      memcpy(&request, parser.buf + LINK_HEADER, sizeof(request));
      requested = true;
    }
  }
  if (requested) answer(request);

  static unsigned long reportMs = 0;
  if (millis() - reportMs >= REPORT_INTERVAL_MS) {
    reportMs = millis();
    Serial.printf("captures=%u %s/div %s set=%uHz real=%uHz redo=%u crcErr=%u%s\n", (unsigned)captures,
                  timebase < 0 ? "---" : TIMEBASES[timebase].name, CHANNEL_NAMES[channels], (unsigned)setHz, (unsigned)realHz, (unsigned)retries,
                  (unsigned)parser.crcErrors, selfTestOk ? "" : " SELF TEST FAILED");
    captures = 0;
  }
  delay(1);
}

#endif  // WORKER_H
