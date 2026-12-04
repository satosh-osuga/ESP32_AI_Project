#ifndef SPEAKER_H
#define SPEAKER_H

// TCPで受信した生PCM（16bit LE ステレオ、AUDIO_SAMPLE_RATE）を PCM5102A（I2S）で再生する。
// 受信と再生は専用タスク（core 1）で行い、メインループ（Web/LED）とは独立して動作する。
// 接続は1つだけで、新しい接続が来たら古い接続を閉じて切り替える。

#include <WiFi.h>
#include <ESP_I2S.h>
#include <esp_heap_caps.h>
#include "config.h"

static_assert(AUDIO_BUFFER_SIZE % 4 == 0, "AUDIO_BUFFER_SIZE must be a multiple of 4");
static_assert(AUDIO_PREBUFFER_SIZE < AUDIO_BUFFER_SIZE, "AUDIO_PREBUFFER_SIZE is too large");

static I2SClass i2s;
static WiFiServer audioServer(AUDIO_PORT);
static uint8_t* ringBuf = nullptr;

static volatile bool speakerConnected = false;
static volatile bool speakerPlaying = false;
static volatile uint32_t speakerPeer = 0;  // 接続元IP
static volatile uint8_t speakerVolume = DEFAULT_VOLUME;

// ========== 操作・状態 ==========
void speakerSetVolume(int v) { speakerVolume = constrain(v, 0, 100); }
bool speakerIsConnected() { return speakerConnected; }

// 状態をJSONの断片で返す
String speakerStatusJson() {
  const char* state = speakerPlaying ? "playing" : (speakerConnected ? "connected" : "waiting");
  String s = "\"state\":\"" + String(state) + "\"";
  s += ",\"source\":\"" + (speakerConnected ? IPAddress(speakerPeer).toString() : String("")) + "\"";
  s += ",\"rate\":" + String((unsigned long)AUDIO_SAMPLE_RATE);
  s += ",\"volume\":" + String(speakerVolume);
  return s;
}

// ========== 受信・再生タスク ==========
static void speakerTask(void*) {
  WiFiClient client;
  static int16_t chunk[512];  // 256フレーム（約5ms）
  size_t head = 0;            // 書き込み位置
  size_t tail = 0;            // 読み出し位置（常に4の倍数）
  size_t used = 0;
  unsigned long firstDataMs = 0;
  bool listening = false;

  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      if (client) client.stop();
      speakerConnected = false;
      speakerPlaying = false;
      head = tail = used = 0;
      delay(200);
      continue;
    }
    if (!listening) {
      audioServer.begin();
      audioServer.setNoDelay(true);
      listening = true;
    }

    // 新しい接続は古い接続と入れ替える（切断を検知できない送信元が残っても繋ぎ直せる）
    if (audioServer.hasClient()) {
      if (client) client.stop();
      client = audioServer.accept();
      head = tail = used = 0;
      speakerPlaying = false;
      speakerPeer = (uint32_t)client.remoteIP();
      speakerConnected = true;
      Serial.print("Audio client connected: ");
      Serial.println(client.remoteIP());
    }

    // 受信：バッファに空きがある分だけ読む（満杯ならTCPのフロー制御で送信側が待つ）
    while (speakerConnected && used < AUDIO_BUFFER_SIZE) {
      int avail = client.available();
      if (avail <= 0) break;
      size_t space = min(AUDIO_BUFFER_SIZE - head, AUDIO_BUFFER_SIZE - used);
      int n = client.read(ringBuf + head, min((size_t)avail, space));
      if (n <= 0) break;
      if (used == 0) firstDataMs = millis();
      head = (head + n) % AUDIO_BUFFER_SIZE;
      used += n;
    }

    bool closed = speakerConnected && !client.connected() && client.available() <= 0;

    // プリバッファが溜まるか、一定時間経過で再生開始
    if (!speakerPlaying && used >= 4 &&
        (used >= AUDIO_PREBUFFER_SIZE || closed || millis() - firstDataMs >= AUDIO_PREBUFFER_MAX_WAIT_MS)) {
      speakerPlaying = true;
    }

    if (speakerPlaying && used >= 4) {
      size_t len = min(sizeof(chunk), min(used, AUDIO_BUFFER_SIZE - tail)) & ~(size_t)3;
      memcpy(chunk, ringBuf + tail, len);
      tail = (tail + len) % AUDIO_BUFFER_SIZE;
      used -= len;

      // 音量（2乗カーブ）
      int vol = speakerVolume;
      int32_t gain = (vol * vol * 256) / 10000;
      for (size_t i = 0; i < len / 2; i++) chunk[i] = (int16_t)(((int32_t)chunk[i] * gain) >> 8);
      i2s.write((const uint8_t*)chunk, len);  // DMAが空くまで待つ
    } else {
      speakerPlaying = false;  // データ切れ → 溜め直す（I2Sは自動で無音になる）
      if (closed) {
        client.stop();
        speakerConnected = false;
        head = tail = used = 0;
        Serial.println("Audio client disconnected");
      }
      delay(2);
    }
  }
}

// 初期化：バッファ確保・I2S開始・タスク起動（WiFi.mode設定後に呼ぶ）
bool speakerInit() {
  ringBuf = (uint8_t*)heap_caps_malloc(AUDIO_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!ringBuf) ringBuf = (uint8_t*)heap_caps_malloc(AUDIO_BUFFER_SIZE, MALLOC_CAP_8BIT);
  if (!ringBuf) {
    Serial.println("Speaker: buffer allocation failed");
    return false;
  }
  i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
  if (!i2s.begin(I2S_MODE_STD, AUDIO_SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("Speaker: I2S setup failed");
    return false;
  }
  return xTaskCreatePinnedToCore(speakerTask, "speaker", 8 * 1024, nullptr, 5, nullptr, 1) == pdPASS;
}

#endif  // SPEAKER_H
