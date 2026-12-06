// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef PLAYER_H
#define PLAYER_H

// NASの共有フォルダ（SMB）またはHTTP/HTTPSのMP3を、PCM5102A（I2S）でステレオ再生する。
// NAS_CONFIG_FILE にNASが設定されていればフォルダ内のMP3を自動でプレイリストにし、
// 未設定なら PLAYLIST_FILE（1行1URL）を使う。どちらもSFTPで更新すると自動的に読み直す。
// 再生は専用タスク（core 1）で動かし、メインループ（Web/SFTP）とは独立して動作する。

#include <WiFi.h>
#include <HTTPClient.h>
#include <ESP_I2S.h>
#include <FFat.h>
#include <vector>
#include <esp_heap_caps.h>
#include "config.h"
#include "Source.h"
#include "NasSmb.h"
#include "NasList.h"
#include "Spectrum.h"

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

// ========== 状態 ==========
enum PlayerState { PLAYER_IDLE, PLAYER_CONNECTING, PLAYER_BUFFERING, PLAYER_PLAYING, PLAYER_PAUSED, PLAYER_ERROR };

void displayTrackGap();  // Display.h：曲のつなぎ目で、変更された表示設定を保存する

static I2SClass i2s;
static bool i2sStarted = false;
static uint32_t i2sRate = 0;

static mp3dec_t mp3d;
static int16_t pcmBuf[MINIMP3_MAX_SAMPLES_PER_FRAME];  // 1152サンプル×2ch

static uint8_t* streamBuf = nullptr;                   // 受信バッファ（PSRAM優先）
static SemaphoreHandle_t playerMutex = nullptr;

static std::vector<String> playlist;                   // playerMutexで保護（書き換えるのは再生タスクのみ）
static String currentUrl;                              // playerMutexで保護
static int currentIndex = -1;                          // playerMutexで保護
static String playerError;                             // playerMutexで保護

// プレイリスト内で同じフォルダーの曲が連続する範囲を、1つのフォルダーとして扱う
struct Folder {
  String name;    // 表示名
  int start;      // 先頭の曲の位置
  int count;      // 曲数
};
static std::vector<Folder> folders;                    // playerMutexで保護
static uint32_t listVersion = 0;                       // playerMutexで保護。一覧が変わるたびに増やす
static portMUX_TYPE folderMux = portMUX_INITIALIZER_UNLOCKED;
static volatile int reqFolder = -1;                    // 選択されたフォルダー（-1なし）。folderMuxで保護
static volatile int reqFolderStep = 0;                 // 前後のフォルダーへの移動量。folderMuxで保護
// 再生モード（曲が終わったとき・次へ/前へ のときの動き）
enum PlayMode : uint8_t {
  PLAYMODE_NORMAL = 0,         // 全曲を順番に（末尾の次は先頭）
  PLAYMODE_FOLDER_REPEAT = 1,  // いまのフォルダーの中で繰り返す
  PLAYMODE_FOLDER_RANDOM = 2,  // いまのフォルダーの中でランダムに
  PLAYMODE_ONE_REPEAT = 3,     // 1曲を繰り返す（次へ/前へ を押すと、その曲へ移って繰り返す）
  PLAYMODE_COUNT = 4
};
static volatile uint8_t playerMode = PLAYMODE_NORMAL;
static volatile int reqTrack = -1;                     // 選択された曲の位置（-1なし）。folderMuxで保護

static volatile PlayerState playerState = PLAYER_IDLE;
static volatile bool reqReload = true;                 // 設定・プレイリストの読み直し → 先頭から再生
static volatile bool reqNext = false;
static volatile bool reqPrev = false;
static volatile bool playerPaused = false;
static volatile uint8_t playerVolume = DEFAULT_VOLUME;
static volatile uint32_t playerRate = 0;
static volatile uint32_t playerBitrate = 0;  // 再生中の曲の平均ビットレート（kbps）
static volatile uint8_t playerChannels = 0;

static volatile bool nasMode = false;                  // true: NAS、false: playlist.txt
static volatile bool nasFallback = false;              // NASに接続できず playlist.txt で代替中
static volatile bool reqListReload = false;            // 代替中の playlist.txt 読み直し
static volatile bool nasNoSource = false;              // NASに接続できず、playlist.txt にも曲が無い
static bool scanOk = false;                            // 直近のNAS列挙が成功したか
static unsigned long lastScanMs = 0;
static volatile bool playerStarting = true;            // 起動して最初の一覧を作り終えるまで（スプラッシュ画面を出す）
static volatile bool reqStop = false;                  // スリープ前の停止の依頼
static volatile bool playerStopped = false;            // 通信を閉じて、再生タスクが止まった

// 設定・プレイリスト更新の監視（サイズ+内容のハッシュ。2回連続で同じ値になったら読み込む＝アップロード途中を避ける）
static String lastLoadedSig = "";
static String pendingSig = "";
static unsigned long lastPlaylistCheckMs = 0;

const int PLAYLIST_MAX_ENTRIES = 100;                  // playlist.txt の最大行数

// ========== スリープをまたぐ引き継ぎ ==========
// 音量・再生モード・再生中の曲は、ディープスリープ中も内容が残る RTC メモリーに置く（フラッシュには書かない）。
// 電源の入れ直しやリセットでは RTC メモリーは初期化されるので、引き継ぐのはスリープからの復帰だけ
struct SleepResume {
  bool valid;
  uint8_t volume;
  uint8_t mode;
  char track[512];  // 再生中の曲（NASのパスまたはURL）。長すぎる場合は空
};
static RTC_DATA_ATTR SleepResume sleepResume;
static String resumeTrack;  // 復帰後、一覧を読み込んだら再生する曲（起動後は再生タスクだけが書き換える）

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
  f.print("# Not used while a NAS is configured in nas.txt.\r\n");
  f.print("#http://example.com/music/song1.mp3\r\n");
  f.print("#https://example.com/music/song2.mp3\r\n");
  f.close();
  return true;
}

// ファイルの状態を表す文字列（サイズ+内容のハッシュ）
// 更新時刻は使わない：getLastWrite()の値はタイムゾーン設定で変わるため、NTP開始時に誤検知する
static String fileSignature(const char* path) {
  File f = FFat.open(path, "r");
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

static String sourceSignature() {
  return fileSignature(PLAYLIST_FILE) + "/" + fileSignature(NAS_CONFIG_FILE);
}

// playlist.txt のURLを読み込む
static void readPlaylistFile(std::vector<String>& list) {
  File f = FFat.open(PLAYLIST_FILE, "r");
  if (!f) return;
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

// パスまたはURLのフォルダー部分
static String dirOf(const String& entry) {
  const String label = entryLabel(entry);
  int slash = label.lastIndexOf('/');
  return slash < 0 ? String() : label.substring(0, slash);
}

// 表示名：NASは設定フォルダーからの相対パス
static String folderName(const String& dir) {
  if (nasMode && nasConfig.dlna) return dir.length() ? dir : String("(ルート)");
  if (nasConfig.folder.length()) {
    if (dir == nasConfig.folder) return "(ルート)";
    if (dir.startsWith(nasConfig.folder + "/")) return dir.substring(nasConfig.folder.length() + 1);
  }
  return dir.length() ? dir : String("(ルート)");
}

// 曲の一覧とフォルダーの一覧を差し替える（再生タスクから呼ぶ）
static void setPlaylist(std::vector<String>& list) {
  std::vector<Folder> newFolders;
  String dir;
  for (int i = 0; i < (int)list.size(); i++) {
    String d = dirOf(list[i]);
    if (newFolders.empty() || d != dir) {
      dir = d;
      newFolders.push_back({ folderName(d), i, 0 });
    }
    newFolders.back().count++;
  }
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  playlist.swap(list);
  folders.swap(newFolders);
  listVersion++;
  xSemaphoreGive(playerMutex);
}

// 曲の位置が属するフォルダー（無ければ -1）。playerMutexを取得して呼ぶ
static int folderOf(int index) {
  if (index < 0 || index >= (int)playlist.size()) return -1;
  for (int i = (int)folders.size() - 1; i >= 0; i--) {
    if (index >= folders[i].start) return i;
  }
  return -1;
}

// フォルダー移動の要求を取り消す／取り出す
static void takeFolderRequest(int& selected, int& step) {
  portENTER_CRITICAL(&folderMux);
  selected = reqFolder;
  step = reqFolderStep;
  reqFolder = -1;
  reqFolderStep = 0;
  portEXIT_CRITICAL(&folderMux);
}

// 曲の指定を取り出す（なければ -1）
static int takeTrackRequest() {
  portENTER_CRITICAL(&folderMux);
  int track = reqTrack;
  reqTrack = -1;
  portEXIT_CRITICAL(&folderMux);
  return track;
}

static void setPlayerError(const String& error) {
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  playerError = error;
  xSemaphoreGive(playerMutex);
}

// 内部RAMの残り（現在、起動してからの最小、連続して確保できる最大）をシリアルに出す
static void printInternalHeap() {
  Serial.printf("Internal RAM: free %u, min %u, largest block %u bytes\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

// 設定を読み直してプレイリストを作る（再生タスクから呼ぶ）
static void loadSource() {
  PsramPreferred psram;  // 一覧は外部RAMに置く
  nasDisconnect();
  loadNasConfig();
  nasFailCount = 0;
  nasFallback = false;
  nasNoSource = false;
  nasMode = nasConfig.enabled();

  // 列挙中は空にしておく（差し替えるので、previous には前の一覧が入る）
  std::vector<String> previous;
  setPlaylist(previous);
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  currentIndex = -1;
  currentUrl = "";
  playerError = "";
  xSemaphoreGive(playerMutex);

  std::vector<String> list;
  if (nasMode) {
    playerState = PLAYER_CONNECTING;
    // 起動して最初は、保存してある一覧を読んで、列挙した結果と比べる（同じならファイルを書き換えない）
    if (playerStarting && nasListLoad(list)) previous.swap(list);
    scanOk = nasScanAndSave(list, previous);
    lastScanMs = millis();
    if (!scanOk) {
      list.clear();
      setPlayerError(nasLastError);
    }
  } else {
    readPlaylistFile(list);
  }
  Serial.printf("Playlist loaded (%s): %u entries\n", nasMode ? "NAS" : "playlist.txt", (unsigned)list.size());
  setPlaylist(list);
  playerStarting = false;
  printInternalHeap();
}

// NASのフォルダを定期的に列挙し直す（曲と曲の間で呼ぶ）。cur は新しい一覧での位置に直す
static void refreshNasList(int& cur) {
  if (!nasMode || millis() - lastScanMs < (scanOk ? NAS_RESCAN_INTERVAL_MS : NAS_RETRY_INTERVAL_MS)) return;
  PsramPreferred psram;  // 一覧は外部RAMに置く
  std::vector<String> list;
  scanOk = nasScanAndSave(list, playlist);  // 一覧を書き換えるのは再生タスクだけなので、読み出しに排他は不要
  lastScanMs = millis();
  if (!scanOk) {  // 失敗したら今の一覧を使い続ける
    setPlayerError(nasLastError);
    return;
  }
  setPlayerError("");
  // 一覧を書き換えるのは再生タスクだけなので、ここでの読み出しに排他は不要
  if (cur >= 0 && cur < (int)playlist.size()) {
    auto it = std::find(list.begin(), list.end(), playlist[cur]);
    if (it != list.end()) cur = it - list.begin();
    else cur = min(cur - 1, (int)list.size() - 1);  // 曲が消えた：同じ位置の曲から
  }
  setPlaylist(list);
}

// NASの失敗が続いたら playlist.txt の再生に切り替える（曲と曲の間で呼ぶ）。
// playlist.txt に曲が無ければ切り替えず、NASへの接続を試し続ける
static void checkNasFallback(int& cur) {
  if (!nasMode) return;
  if (nasFailCount < NAS_MAX_FAILURES) {
    nasNoSource = false;
    return;
  }
  std::vector<String> list;
  readPlaylistFile(list);
  nasNoSource = list.empty();
  if (list.empty()) {
    setPlayerError(nasLastError + " / playlist.txt に曲が無いためNASへの接続を続けます");
    return;
  }
  Serial.printf("NAS unavailable (%d failures). Playing playlist.txt instead\n", nasFailCount);
  nasDisconnect();
  setPlayerError("NASに接続できないため playlist.txt を再生中: " + nasLastError);
  setPlaylist(list);
  nasFallback = true;  // LED表示が途切れないよう、nasModeより先に設定する
  nasMode = false;
  cur = -1;
}

// 代替中に playlist.txt が更新されたら読み直す（NASへは再接続しない）
static void reloadFallbackList(int& cur) {
  std::vector<String> list;
  readPlaylistFile(list);
  Serial.printf("Playlist reloaded (fallback): %u entries\n", (unsigned)list.size());
  nasNoSource = list.empty();
  setPlaylist(list);
  cur = -1;
}

// LED表示用の状態
bool playerNasError() { return nasMode && nasFailCount > 0; }  // NASに接続できず再試行中
bool playerNasFallback() { return nasFallback; }               // playlist.txt で代替中
bool playerNasNoSource() { return nasNoSource; }               // NASも playlist.txt も再生できない
bool playerIsStarting() { return playerStarting; }             // 起動して最初の一覧を作っている

// メインループから定期的に呼ぶ：プレイリスト・NAS設定の更新を検知して読み直しを依頼する
void playerPoll() {
  if (millis() - lastPlaylistCheckMs < PLAYLIST_CHECK_INTERVAL_MS) return;
  lastPlaylistCheckMs = millis();
  ensureNasConfigFile();  // 動作中に消されたら、初期値で作り直す（読み直しは1回で済むよう、署名を取る前に作る）
  String sig = sourceSignature();
  if (sig == lastLoadedSig) {
    pendingSig = sig;
    return;
  }
  if (sig == pendingSig) {  // 前回確認時と同じ＝書き込み完了とみなす
    // 署名は "playlist.txt/nas.txt"
    bool nasChanged = sig.substring(sig.indexOf('/')) != lastLoadedSig.substring(lastLoadedSig.indexOf('/'));
    lastLoadedSig = sig;
    if (nasChanged || (!nasMode && !nasFallback)) reqReload = true;
    else if (nasFallback) reqListReload = true;
    // NASを使用中の playlist.txt の更新は、代替に切り替えるときに読む
  } else {
    pendingSig = sig;
  }
}

// ========== 操作 ==========
void playerNext() { reqNext = true; }
void playerPrev() { reqPrev = true; }
void playerRescan() { reqReload = true; }
// スイッチ処理タスクとメインループ（Web API）の両方から呼ばれるため、反転は排他する
static portMUX_TYPE pauseMux = portMUX_INITIALIZER_UNLOCKED;
void playerTogglePause() {
  portENTER_CRITICAL(&pauseMux);
  playerPaused = !playerPaused;
  portEXIT_CRITICAL(&pauseMux);
}
void playerSetVolume(int v) { playerVolume = constrain(v, 0, 100); }
// 再生モード：指定した番号にする。範囲外なら次のモードへ（通常 → フォルダーリピート → フォルダーランダム → 1曲リピート → 通常）
void playerSetMode(int mode) {
  playerMode = (mode >= 0 && mode < PLAYMODE_COUNT) ? (uint8_t)mode : (uint8_t)((playerMode + 1) % PLAYMODE_COUNT);
}

// フォルダー操作：移動先の先頭の曲から再生する（一時停止中なら再開する）
static void playerResume() {
  portENTER_CRITICAL(&pauseMux);
  playerPaused = false;
  portEXIT_CRITICAL(&pauseMux);
}
void playerSelectFolder(int index) {
  if (index < 0) return;
  portENTER_CRITICAL(&folderMux);
  reqFolder = index;
  reqFolderStep = 0;
  portEXIT_CRITICAL(&folderMux);
  playerResume();
}
void playerSelectTrack(int index) {  // プレイリスト内の位置（0始まり）の曲を再生する
  if (index < 0) return;
  portENTER_CRITICAL(&folderMux);
  reqTrack = index;
  portEXIT_CRITICAL(&folderMux);
  playerResume();
}
void playerStepFolder(int step) {  // -1: 前のフォルダー、+1: 次のフォルダー
  portENTER_CRITICAL(&folderMux);
  reqFolderStep = reqFolderStep + step;
  portEXIT_CRITICAL(&folderMux);
  playerResume();
}

// スリープの直前に呼ぶ：復帰後に引き継ぐ内容を保存する
void playerSaveForSleep() {
  if (!playerMutex) return;
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  // 引き継ぎ待ちの曲があれば（NASにまだつながらず playlist.txt を再生中など）、その曲を残す
  const String track = resumeTrack.length() ? resumeTrack : currentUrl;
  xSemaphoreGive(playerMutex);
  sleepResume.volume = playerVolume;
  sleepResume.mode = playerMode;
  strlcpy(sleepResume.track, track.length() < sizeof(sleepResume.track) ? track.c_str() : "", sizeof(sleepResume.track));
  sleepResume.valid = true;
}

// 起動時に呼ぶ（画面と再生タスクの起動前）：スリープからの復帰なら、保存した内容に戻す
void playerRestoreAfterSleep() {
  if (!sleepResume.valid) return;
  sleepResume.valid = false;
  playerSetVolume(sleepResume.volume);
  playerSetMode(sleepResume.mode);
  resumeTrack = sleepResume.track;
  Serial.printf("Resumed after sleep: volume %u, mode %u, track %s\n", (unsigned)playerVolume, (unsigned)playerMode,
                resumeTrack.c_str());
}

// スリープの前に呼ぶ：再生をやめて通信を閉じ、再生タスクを止めるように依頼する
void playerRequestStop() { reqStop = true; }

// 再生タスクが止まるまで、最長 timeoutMs 待つ。止まったら true
bool playerWaitStopped(unsigned long timeoutMs) {
  const unsigned long startMs = millis();
  while (!playerStopped && millis() - startMs < timeoutMs) delay(10);
  return playerStopped;
}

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
  String error = playerError;
  int folder = folderOf(idx);
  uint32_t version = listVersion;
  xSemaphoreGive(playerMutex);
  String s = "\"player\":{\"state\":\"" + String(stateName(playerState)) + "\"";
  s += ",\"index\":" + String(idx + 1);
  s += ",\"count\":" + String(count);
  s += ",\"url\":\"" + jsonEscape(entryLabel(url)) + "\"";
  s += ",\"source\":\"" + String(nasMode ? "nas" : "list") + "\"";
  s += ",\"type\":\"" + String(nasConfig.dlna ? "dlna" : "smb") + "\"";
  s += ",\"error\":\"" + jsonEscape(error) + "\"";
  s += ",\"nas\":\"" + String(nasFallback ? "fallback" : !nasMode ? "off" : nasFailCount > 0 ? "error" : "ok") + "\"";
  s += ",\"nas_failures\":" + String(nasFailCount);
  s += ",\"rate\":" + String((unsigned long)playerRate);
  s += ",\"channels\":" + String(playerChannels);
  s += ",\"folder\":" + String(folder);
  s += ",\"list_ver\":" + String((unsigned long)version);
  s += ",\"mode\":" + String(playerMode);
  s += ",\"volume\":" + String(playerVolume) + "}";
  return s;
}

// フォルダーの一覧をJSONで返す
String playerFoldersJson() {
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  String s = "{\"ver\":" + String((unsigned long)listVersion) + ",\"folders\":[";
  for (size_t i = 0; i < folders.size(); i++) {
    if (i) s += ",";
    s += "{\"name\":\"" + jsonEscape(folders[i].name) + "\",\"tracks\":" + String(folders[i].count) + "}";
  }
  xSemaphoreGive(playerMutex);
  return s + "]}";
}

// 指定したフォルダーの曲名の一覧をJSONで返す（先頭の曲のプレイリスト内の位置 start と、曲名 n。URLなら u が 1）
// 曲名はフォルダー・拡張子（.mp3）を除いたファイル名。URLのときは、%XX を戻さずに返す（Web画面で戻す）
String playerTracksJson(int folder) {
  xSemaphoreTake(playerMutex, portMAX_DELAY);
  if (folder < 0 || folder >= (int)folders.size()) {
    xSemaphoreGive(playerMutex);
    return "{\"start\":0,\"tracks\":[]}";
  }
  const int start = folders[folder].start;
  const int count = folders[folder].count;
  String s = "{\"start\":" + String(start) + ",\"tracks\":[";
  for (int i = start; i < start + count && i < (int)playlist.size(); i++) {
    String name = entryLabel(playlist[i]);
    bool url = name.startsWith("http://") || name.startsWith("https://");
    if (url) {
      int q = name.indexOf('?');
      if (q >= 0) name = name.substring(0, q);
    }
    name = name.substring(name.lastIndexOf('/') + 1);
    String lower = name;
    lower.toLowerCase();
    if (lower.endsWith(".mp3")) name = name.substring(0, name.length() - 4);
    if (i > start) s += ",";
    s += "{\"n\":\"" + jsonEscape(name) + "\",\"u\":" + String(url ? 1 : 0) + "}";
  }
  xSemaphoreGive(playerMutex);
  return s + "]}";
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

// ========== HTTPの取得元 ==========
class HttpSource : public AudioSource {
public:
  ~HttpSource() override { http.end(); }

  bool open(const String& url) {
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
      return false;
    }
    stream = http.getStreamPtr();
    total = http.getSize();  // 不明なら -1
    return true;
  }

  int size() const { return total; }

  int read(uint8_t* dst, size_t max) override {
    int avail = stream->available();
    if (avail <= 0) return 0;
    int n = stream->read(dst, min((size_t)avail, max));
    if (n <= 0) return 0;
    received += n;
    return n;
  }

  bool ended() override {
    return (total > 0 && received >= (size_t)total) || (!http.connected() && stream->available() <= 0);
  }

private:
  HTTPClient http;
  WiFiClient* stream = nullptr;
  int total = -1;
  size_t received = 0;
};

// ========== 再生 ==========
static bool abortRequested() {
  return reqStop || reqReload || reqListReload|| reqNext || reqPrev || reqFolder >= 0 || reqFolderStep != 0 || reqTrack >= 0;
}

// 1曲をデコードして出力する。曲の終わり・中断要求で true、失敗で false を返す
static bool decodeStream(AudioSource& src) {
  mp3dec_init(&mp3d);
  const size_t cap = STREAM_BUFFER_SIZE;
  size_t bufLen = 0, bufPos = 0;
  size_t skipRemaining = 0;     // ID3v2タグの読み飛ばし残り
  bool id3Checked = false;
  bool started = false;         // プリバッファ完了
  bool ok = true;
  unsigned long lastDataMs = millis();
  playerRate = 0;
  playerBitrate = 0;
  playerChannels = 0;
  playerState = PLAYER_BUFFERING;
  uint64_t bitrateSum = 0, bitrateSamples = 0;  // 平均ビットレートの計算用（VBRはフレームごとに変わる）

  for (;;) {
    if (abortRequested()) break;
    if (WiFi.status() != WL_CONNECTED) { ok = false; break; }

    if (playerPaused) {
      playerState = PLAYER_PAUSED;
      lastDataMs = millis();
      src.idle();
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
      int n = src.read(streamBuf + bufLen, cap - bufLen);
      if (n < 0) ok = false;
      if (n <= 0) break;
      bufLen += n;
      lastDataMs = millis();
    }
    if (!ok) break;
    bool ended = src.ended();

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
    bitrateSum += (uint64_t)info.bitrate_kbps * samples;
    bitrateSamples += samples;
    playerBitrate = (uint32_t)((bitrateSum + bitrateSamples / 2) / bitrateSamples);
    playerState = PLAYER_PLAYING;

    // 画面のスペクトラム用（音量を下げても表示が小さくならないよう、適用前に渡す）
    spectrumFeed(pcmBuf, samples, info.channels, info.hz);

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

  return ok;
}

// NASのファイル（共有内のパス）またはURLを開いて再生する
static bool playTrack(const String& track, bool fromNas) {
  if (fromNas && nasConfig.dlna) {  // DLNA：項目の URL を HTTP で取得する
    HttpSource src;
    if (!src.open(entryUrl(track))) {
      setPlayerError("DLNA: cannot open " + entryLabel(track));
      return false;
    }
    Serial.printf("Playing: %s (%d bytes)\n", entryLabel(track).c_str(), src.size());
    setPlayerError("");
    return decodeStream(src);
  }
  if (fromNas) {
    SmbSource src;
    if (!src.open(track)) {
      setPlayerError(nasLastError);
      return false;
    }
    Serial.printf("Playing: %s (%u bytes)\n", track.c_str(), (unsigned)src.fileSize());
    setPlayerError("");
    bool ok = decodeStream(src);
    if (!ok) setPlayerError(nasLastError);
    return ok;
  }
  HttpSource src;
  if (!src.open(track)) return false;
  Serial.printf("Playing: %s (%d bytes)\n", track.c_str(), src.size());
  return decodeStream(src);
}

// 再生タスク：プレイリストを順に再生し、末尾まで来たら先頭に戻る
static void playerTask(void*) {
  int cur = -1;
  bool lastPlayOk = true;  // 直前の曲を再生できたか（失敗した曲を1曲リピートで繰り返さないため）
  for (;;) {
    if (reqStop) {  // スリープ前：曲の通信は閉じ終わっている。NASの接続も閉じて、ここで止まる
      nasDisconnect();
      playerStopped = true;
      vTaskSuspend(nullptr);
    }
    if (WiFi.status() != WL_CONNECTED) {
      nasDisconnect();
      playerState = PLAYER_IDLE;
      delay(500);
      continue;
    }

    if (reqReload) {
      reqReload = false;
      reqNext = false;
      reqPrev = false;
      reqListReload = false;
      int selected, step;
      takeFolderRequest(selected, step);  // 読み直し前の一覧への指定は捨てる
      takeTrackRequest();
      loadSource();
      cur = -1;
    } else if (reqListReload) {
      reqListReload = false;
      if (nasFallback) reloadFallbackList(cur);
    } else {
      refreshNasList(cur);
    }
    checkNasFallback(cur);

    // 次に再生する曲を決める
    String url;
    int idx = -1;
    int selected, step;
    takeFolderRequest(selected, step);
    int track = takeTrackRequest();
    xSemaphoreTake(playerMutex, portMAX_DELAY);
    int n = (int)playlist.size();
    if (n > 0) {
      int nf = (int)folders.size();
      bool hasSelected = selected >= 0 && selected < nf;
      if (track >= 0 && track < n) {  // 曲の指定（Web画面の曲名一覧）
        idx = track;
      } else if (hasSelected || step != 0) {  // フォルダー移動：移動先の先頭の曲
        int base = hasSelected ? selected : max(folderOf(cur), 0);
        idx = folders[((base + step) % nf + nf) % nf].start;
      } else {
        // 次の曲：再生モードに応じて決める。曲が終わったとき（手動でないとき）の1曲リピートは同じ曲
        const bool manualNext = reqNext, manualPrev = reqPrev;
        const uint8_t mode = playerMode;
        const int f = folderOf(cur);
        if (mode == PLAYMODE_ONE_REPEAT && !manualNext && !manualPrev && lastPlayOk && cur >= 0 && cur < n) {
          idx = cur;
        } else if (f >= 0 && (mode == PLAYMODE_FOLDER_REPEAT || mode == PLAYMODE_FOLDER_RANDOM)) {
          const int start = folders[f].start, cnt = folders[f].count, off = cur - start;
          if (mode == PLAYMODE_FOLDER_RANDOM && cnt > 1) {  // いまの曲以外から選ぶ
            int r = (int)(esp_random() % (uint32_t)(cnt - 1));
            idx = start + (r >= off ? r + 1 : r);
          } else if (manualPrev) {
            idx = start + (off - 1 + cnt) % cnt;
          } else {
            idx = start + (off + 1) % cnt;
          }
        } else if (manualPrev) {
          idx = (cur <= 0 || cur > n) ? n - 1 : cur - 1;
        } else {
          idx = (cur + 1) % n;
        }
      }
      // スリープからの復帰後、一覧ができたとき：操作で曲が指定されていなければ、前の曲から再生する。
      // NASにつながらず playlist.txt で代替している間は、曲が見つからなくても覚えておく
      if (resumeTrack.length()) {
        auto it = std::find(playlist.begin(), playlist.end(), resumeTrack);
        const bool found = it != playlist.end();
        if (found && track < 0 && !hasSelected && step == 0) idx = it - playlist.begin();
        if (found || !nasFallback) resumeTrack = "";
      }
      url = playlist[idx];
    }
    reqNext = false;
    reqPrev = false;
    currentIndex = idx;
    currentUrl = url;
    xSemaphoreGive(playerMutex);

    if (idx < 0) {
      cur = -1;
      playerState = (nasMode && !scanOk) ? PLAYER_ERROR : PLAYER_IDLE;
      delay(300);
      continue;
    }
    cur = idx;

    displayTrackGap();  // 曲のつなぎ目は音が途切れても目立たないので、ここで設定を書き込む
    playerState = PLAYER_CONNECTING;
    bool ok = playTrack(url, nasMode);
    lastPlayOk = ok;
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
  listVersion = esp_random();  // 再起動の前後で同じ値にならないようにする（Web画面の更新検知用）
  streamBuf = (uint8_t*)heap_caps_malloc(STREAM_BUFFER_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!streamBuf) streamBuf = (uint8_t*)heap_caps_malloc(STREAM_BUFFER_SIZE, MALLOC_CAP_8BIT);
  if (!playerMutex || !streamBuf) {
    Serial.println("Player: buffer allocation failed");
    return false;
  }
  if (!ensurePlaylistFile()) Serial.println("Failed to create playlist file");
  if (!ensureNasConfigFile()) Serial.println("Failed to create NAS config file");
  lastLoadedSig = pendingSig = sourceSignature();  // 読み込みは再生タスクがWiFi接続後に行う
  // TLS・SMBとMP3デコードのスタックを見込んで大きめに確保（core 1、メインループより高優先度）
  xTaskCreatePinnedToCore(playerTask, "player", 32 * 1024, nullptr, 5, nullptr, 1);
  return true;
}

#endif  // PLAYER_H
