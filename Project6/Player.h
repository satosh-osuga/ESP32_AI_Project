#ifndef PLAYER_H
#define PLAYER_H

// インターネット上のMP3をHTTP/HTTPSで取得し、PCM5102A（I2S）でステレオ再生する。
// プレイリストは FATFS の PLAYLIST_FILE（1行1URL）。SFTPで更新すると自動的に読み直す。
// 再生は専用タスク（core 1）で動かし、メインループ（Web/SFTP）とは独立して動作する。

#include <WiFi.h>
#include <HTTPClient.h>
#include <ESP_I2S.h>
#include <FFat.h>
#include <vector>
#include <esp_heap_caps.h>
#include "config.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

// ========== 状態 ==========
enum PlayerState { PLAYER_IDLE, PLAYER_CONNECTING, PLAYER_BUFFERING, PLAYER_PLAYING, PLAYER_PAUSED, PLAYER_ERROR };

static I2SClass i2s;
static bool i2sStarted = false;
static uint32_t i2sRate = 0;

static mp3dec_t mp3d;
static int16_t pcmBuf[MINIMP3_MAX_SAMPLES_PER_FRAME];  // 1152サンプル×2ch

static uint8_t* streamBuf = nullptr;                   // 受信バッファ（PSRAM優先）
static SemaphoreHandle_t playerMutex = nullptr;

static std::vector<String> playlist;                   // playerMutexで保護
static String currentUrl;                              // playerMutexで保護
static int currentIndex = -1;                          // playerMutexで保護

static volatile PlayerState playerState = PLAYER_IDLE;
static volatile bool reqReload = false;                // プレイリスト更新 → 先頭から再生
static volatile bool reqNext = false;
static volatile bool reqPrev = false;
static volatile bool playerPaused = false;
static volatile uint8_t playerVolume = DEFAULT_VOLUME;
static volatile uint32_t playerRate = 0;
static volatile uint8_t playerChannels = 0;

// プレイリスト更新の監視（サイズ+内容のハッシュ。2回連続で同じ値になったら読み込む＝アップロード途中を避ける）
static String lastLoadedSig = "";
static String pendingSig = "";
static unsigned long lastPlaylistCheckMs = 0;

const int PLAYLIST_MAX_ENTRIES = 100;

// ========== プレイリストファイル ==========
// プレイリストの雛形（無いときだけ作成）
bool ensurePlaylistFile() {
  if (FFat.exists(PLAYLIST_FILE)) return true;
  Serial.printf("%s not found. Creating template\n", PLAYLIST_FILE);
  File f = FFat.open(PLAYLIST_FILE, "w");
  if (!f) return false;
  f.print("# Playlist: one MP3 URL per line (http:// or https://)\r\n");
  f.print("# Lines starting with # are ignored. Playback loops forever.\r\n");
  f.print("# Upload this file via SFTP: the player reloads it automatically and restarts from the first entry.\r\n");
  f.print("#http://example.com/music/song1.mp3\r\n");
  f.print("#https://example.com/music/song2.mp3\r\n");
  f.close();
  return true;
}

// ファイルの状態を表す文字列（サイズ+内容のハッシュ）
// 更新時刻は使わない：getLastWrite()の値はタイムゾーン設定で変わるため、NTP開始時に誤検知する
static String playlistSignature() {
  File f = FFat.open(PLAYLIST_FILE, "r");
  if (!f) return "";
  uint32_t hash = 2166136261u;  // FNV-1a
  size_t size = 0;
  uint8_t buf[256];
  int n;
  while ((n = f.read(buf, sizeof(buf))) > 0) {
    for (int i = 0; i < n; i++) hash = (hash ^ buf[i]) * 16777619u;
    size += n;
  }
  f.close();
  return String((unsigned long)size) + ":" + String((unsigned long)hash, HEX);
}

// プレイリストを読み込んで差し替える
static void loadPlaylist(const String& sig) {
  std::vector<String> list;
  File f = FFat.open(PLAYLIST_FILE, "r");
  if (f) {
    while (f.available() && (int)list.size() < PLAYLIST_MAX_ENTRIES) {
      String line = f.readStringUntil('\n');
      line.trim();
      if (line.startsWith("\xEF\xBB\xBF")) line = line.substring(3);  // BOM
      if (line.length() == 0 || line[0] == '#') continue;
      String lower = line.substring(0, 8);
      lower.toLowerCase();
      if (!lower.startsWith("http://") && !lower.startsWith("https://")) {
        Serial.printf("playlist: ignored line: %s\n", line.c_str());
        continue;
      }
      list.push_back(line);
    }
    f.close();
  }
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  playlist.swap(list);
  xSemaphoreGive(playerMutex);
  lastLoadedSig = sig;
  reqReload = true;
  Serial.printf("Playlist loaded: %u entries\n", (unsigned)playlist.size());
}

// メインループから定期的に呼ぶ：プレイリストの更新を検知して読み込む
void playerPoll() {
  if (millis() - lastPlaylistCheckMs < PLAYLIST_CHECK_INTERVAL_MS) return;
  lastPlaylistCheckMs = millis();
  String sig = playlistSignature();
  if (sig == lastLoadedSig) {
    pendingSig = sig;
    return;
  }
  if (sig == pendingSig) loadPlaylist(sig);  // 前回確認時と同じ＝書き込み完了とみなす
  else pendingSig = sig;
}

// ========== 操作 ==========
void playerNext() { reqNext = true; }
void playerPrev() { reqPrev = true; }
// スイッチ処理タスクとメインループ（Web API）の両方から呼ばれるため、反転は排他する
static portMUX_TYPE pauseMux = portMUX_INITIALIZER_UNLOCKED;
void playerTogglePause() {
  portENTER_CRITICAL(&pauseMux);
  playerPaused = !playerPaused;
  portEXIT_CRITICAL(&pauseMux);
}
void playerSetVolume(int v) { playerVolume = constrain(v, 0, 100); }

static const char* stateName(PlayerState s) {
  switch (s) {
    case PLAYER_CONNECTING: return "connecting";
    case PLAYER_BUFFERING: return "buffering";
    case PLAYER_PLAYING: return "playing";
    case PLAYER_PAUSED: return "paused";
    case PLAYER_ERROR: return "error";
    default: return "idle";
  }
}

static String jsonEscape(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}

// 再生状態をJSONの断片（"player":{...}）で返す
String playerStatusJson() {
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  String url = currentUrl;
  int idx = currentIndex;
  int count = (int)playlist.size();
  xSemaphoreGive(playerMutex);
  String s = "\"player\":{\"state\":\"" + String(stateName(playerState)) + "\"";
  s += ",\"index\":" + String(idx + 1);
  s += ",\"count\":" + String(count);
  s += ",\"url\":\"" + jsonEscape(url) + "\"";
  s += ",\"rate\":" + String((unsigned long)playerRate);
  s += ",\"channels\":" + String(playerChannels);
  s += ",\"volume\":" + String(playerVolume) + "}";
  return s;
}

// ========== I2S ==========
// サンプリング周波数に合わせてI2Sを（再）設定する
static bool setI2sRate(uint32_t rate) {
  if (i2sStarted && rate == i2sRate) return true;
  bool ok;
  if (!i2sStarted) {
    i2s.setPins(I2S_BCLK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN);
    ok = i2s.begin(I2S_MODE_STD, rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
  } else {
    ok = i2s.configureTX(rate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  }
  if (ok) {
    i2sStarted = true;
    i2sRate = rate;
  } else {
    Serial.printf("I2S setup failed (rate %u)\n", (unsigned)rate);
  }
  return ok;
}

// ========== 再生 ==========
static bool abortRequested() { return reqReload || reqNext || reqPrev; }

// 1曲を再生する。曲の終わり・中断要求で true、失敗で false を返す
static bool playTrack(const String& url) {
  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(8000);
  http.useHTTP10(true);  // チャンク転送を避ける
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setUserAgent("ESP32-Player");
  if (!http.begin(url)) {
    Serial.println("HTTP begin failed");
    return false;
  }
#if ESP_ARDUINO_VERSION_MAJOR >= 4
  // コア4.x以降は指定しないとHTTPS接続が拒否される（3.xは指定なしで検証なし）。begin()の後に呼ぶこと
  http.setInsecure();
#endif
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("HTTP error %d (%s): %s\n", code, HTTPClient::errorToString(code).c_str(), url.c_str());
    http.end();
    return false;
  }
  WiFiClient* s = http.getStreamPtr();
  int total = http.getSize();  // 不明なら -1
  Serial.printf("Playing: %s (%d bytes)\n", url.c_str(), total);

  mp3dec_init(&mp3d);
  const size_t cap = STREAM_BUFFER_SIZE;
  size_t bufLen = 0, bufPos = 0;
  size_t received = 0;
  size_t skipRemaining = 0;     // ID3v2タグの読み飛ばし残り
  bool id3Checked = false;
  bool started = false;         // プリバッファ完了
  bool ok = true;
  unsigned long lastDataMs = millis();
  playerRate = 0;
  playerChannels = 0;
  playerState = PLAYER_BUFFERING;

  for (;;) {
    if (abortRequested()) break;
    if (WiFi.status() != WL_CONNECTED) { ok = false; break; }

    if (playerPaused) {
      playerState = PLAYER_PAUSED;
      lastDataMs = millis();
      delay(50);
      continue;
    }
    if (playerState == PLAYER_PAUSED) playerState = started ? PLAYER_PLAYING : PLAYER_BUFFERING;

    // 受信：空きが少なければ未処理分を先頭へ詰める
    if (bufPos > 0 && cap - bufLen < 8192) {
      memmove(streamBuf, streamBuf + bufPos, bufLen - bufPos);
      bufLen -= bufPos;
      bufPos = 0;
    }
    while (bufLen < cap) {
      int avail = s->available();
      if (avail <= 0) break;
      int n = s->read(streamBuf + bufLen, min((size_t)avail, cap - bufLen));
      if (n <= 0) break;
      bufLen += n;
      received += n;
      lastDataMs = millis();
    }
    bool ended = (total > 0 && received >= (size_t)total) || (!http.connected() && s->available() <= 0);

    // ID3v2タグを読み飛ばす
    if (!id3Checked && (bufLen - bufPos >= 10 || ended)) {
      id3Checked = true;
      if (bufLen - bufPos >= 10 && memcmp(streamBuf + bufPos, "ID3", 3) == 0) {
        const uint8_t* h = streamBuf + bufPos;
        skipRemaining = ((h[6] & 0x7F) << 21) | ((h[7] & 0x7F) << 14) | ((h[8] & 0x7F) << 7) | (h[9] & 0x7F);
        skipRemaining += 10 + ((h[5] & 0x10) ? 10 : 0);
      }
    }
    if (skipRemaining > 0) {
      size_t take = min(skipRemaining, bufLen - bufPos);
      bufPos += take;
      skipRemaining -= take;
    }

    size_t remain = bufLen - bufPos;
    if (!id3Checked || skipRemaining > 0 || (!ended && remain < 8192)) {
      // 受信待ち
      if (millis() - lastDataMs > STREAM_STALL_TIMEOUT_MS) {
        Serial.println("Stream stalled");
        ok = false;
        break;
      }
      delay(5);
      continue;
    }
    if (!started) {
      // プリバッファ（バッファの1/4、または終端まで）が溜まってから再生開始
      if (remain < cap / 4 && !ended) {
        if (millis() - lastDataMs > STREAM_STALL_TIMEOUT_MS) { ok = false; break; }
        delay(5);
        continue;
      }
      started = true;
    }
    if (remain == 0) break;  // 終端

    mp3dec_frame_info_t info;
    int samples = mp3dec_decode_frame(&mp3d, streamBuf + bufPos, remain, pcmBuf, &info);
    if (info.frame_bytes == 0) {
      if (ended) break;  // 残りはMP3フレームとして読めない
      delay(5);
      continue;
    }
    bufPos += info.frame_bytes;
    if (samples <= 0) continue;  // フレームをスキップしただけ

    if (!setI2sRate(info.hz)) { ok = false; break; }
    playerRate = info.hz;
    playerChannels = info.channels;
    playerState = PLAYER_PLAYING;

    // 音量（2乗カーブ）適用とモノラル→ステレオ展開
    int vol = playerVolume;
    int32_t gain = (vol * vol * 256) / 10000;
    if (info.channels == 1) {
      for (int i = samples - 1; i >= 0; i--) {
        int16_t v = (int16_t)(((int32_t)pcmBuf[i] * gain) >> 8);
        pcmBuf[2 * i] = v;
        pcmBuf[2 * i + 1] = v;
      }
    } else {
      for (int i = 0; i < samples * 2; i++) pcmBuf[i] = (int16_t)(((int32_t)pcmBuf[i] * gain) >> 8);
    }
    i2s.write((const uint8_t*)pcmBuf, samples * 4);
  }

  http.end();
  return ok;
}

// 再生タスク：プレイリストを順に再生し、末尾まで来たら先頭に戻る
static void playerTask(void*) {
  int cur = -1;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      playerState = PLAYER_IDLE;
      delay(500);
      continue;
    }

    // 次に再生する曲を決める
    String url;
    int idx = -1;
    xSemaphoreTake(playerMutex, portMAX_DELAY);
    int n = (int)playlist.size();
    if (n > 0) {
      if (reqReload) idx = 0;
      else if (reqPrev) idx = (cur <= 0 || cur > n) ? n - 1 : cur - 1;
      else idx = (cur + 1) % n;
      reqReload = reqNext = reqPrev = false;
      url = playlist[idx];
      currentIndex = idx;
      currentUrl = url;
    } else {
      reqReload = reqNext = reqPrev = false;
      currentIndex = -1;
      currentUrl = "";
    }
    xSemaphoreGive(playerMutex);

    if (idx < 0) {
      cur = -1;
      playerState = PLAYER_IDLE;
      delay(300);
      continue;
    }
    cur = idx;

    playerState = PLAYER_CONNECTING;
    bool ok = playTrack(url);
    if (!ok) {
      playerState = PLAYER_ERROR;
      Serial.printf("Playback failed: %s\n", url.c_str());
      // 失敗時は一定時間待ってから次へ（操作・更新があれば即中断）
      unsigned long t0 = millis();
      while (millis() - t0 < TRACK_RETRY_DELAY_MS && !abortRequested()) delay(50);
    }
  }
}

// 再生機能の初期化：バッファ確保と再生タスクの起動
bool playerInit() {
  playerMutex = xSemaphoreCreateMutex();
  streamBuf = (uint8_t*)heap_caps_malloc(STREAM_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!streamBuf) streamBuf = (uint8_t*)heap_caps_malloc(STREAM_BUFFER_SIZE, MALLOC_CAP_8BIT);
  if (!playerMutex || !streamBuf) {
    Serial.println("Player: buffer allocation failed");
    return false;
  }
  if (!ensurePlaylistFile()) Serial.println("Failed to create playlist file");
  String sig = playlistSignature();
  pendingSig = sig;
  loadPlaylist(sig);
  // TLSハンドシェイクとMP3デコードのスタックを見込んで大きめに確保（core 1、メインループより高優先度）
  xTaskCreatePinnedToCore(playerTask, "player", 24 * 1024, nullptr, 5, nullptr, 1);
  return true;
}

#endif  // PLAYER_H
