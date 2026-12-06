// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef NAS_LIST_H
#define NAS_LIST_H

// NASの曲一覧の保存（FATFS の nasPlayList.txt）。起動時（スプラッシュ画面の表示中）にNASのフォルダを列挙して作る。
// 列挙した結果が前と違うときだけ書き換える。
// 曲ごとの「パスと更新日時のハッシュ値」を内部RAMの表に持ち、追加・更新・削除の判定に使う。
//
// ファイルの形式（UTF-8、行末は CR LF）：
//   # で始まる行は説明
//   Source=サーバー/共有名/フォルダ   … どの nas.txt の設定で作った一覧か
//   Count=曲数                       … 書き込みが途中で切れたファイルを使わないための確認用
//   ハッシュ値(16進8桁) <TAB> 更新日時(UNIX時間・秒) <TAB> サイズ(バイト) <TAB> 共有内のパス
//
// Player.h と同じく、再生タスクから呼ぶこと。

#include <FFat.h>
#include <esp_heap_caps.h>
#include <vector>
#include <algorithm>
#include "config.h"
#include "NasSmb.h"

const char* const NAS_LIST_FILE = "/nasPlayList.txt";
const char* const NAS_LIST_TEMP_FILE = "/nasPlayList.tmp";  // 書き終えてから置き換える

static uint32_t nasHashTable[NAS_MAX_TRACKS];  // 保存してある一覧のハッシュ値（昇順）。内部RAMに置く
static int nasHashCount = 0;
static String nasHashSource;                   // 表を作ったときの設定（空：表は無い）

// このオブジェクトがある間は、小さなメモリー確保も外部RAM（PSRAM）から行う。
// 曲のパス（String）は1つずつが小さいので、指定しないと内部RAMに置かれ、数百曲分で内部RAMが足りなくなって
// 画面転送用のバッファが確保できなくなる（異常終了する）
struct PsramPreferred {
  PsramPreferred() { heap_caps_malloc_extmem_enable(16); }
  ~PsramPreferred() { heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL); }
};

static String nasSourceKey() {
  if (nasConfig.dlna) return "DLNA:" + nasConfig.dlnaUrl + "|" + nasConfig.dlnaName + "|" + nasConfig.server + "/" + nasConfig.dlnaFolder + "/" + nasConfig.dlnaMaxFolders;
  return nasConfig.server + "/" + nasConfig.share + "/" + nasConfig.folder;
}

// 共有内のパスと更新日時のハッシュ値（FNV-1a）
static uint32_t nasTrackHash(const String& path, uint32_t mtime) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < path.length(); i++) hash = (hash ^ (uint8_t)path[i]) * 16777619u;
  for (int i = 0; i < 4; i++) hash = (hash ^ (uint8_t)(mtime >> (8 * i))) * 16777619u;
  return hash;
}

static void nasSetHashTable(const std::vector<NasTrack>& tracks) {
  nasHashCount = min((int)tracks.size(), (int)NAS_MAX_TRACKS);
  for (int i = 0; i < nasHashCount; i++) nasHashTable[i] = nasTrackHash(tracks[i].path, tracks[i].mtime);
  std::sort(nasHashTable, nasHashTable + nasHashCount);
  nasHashSource = nasSourceKey();
}

static bool nasHashKnown(uint32_t hash) {
  return std::binary_search(nasHashTable, nasHashTable + nasHashCount, hash);
}

// 保存してある一覧を読み込む。無い・壊れている・nas.txt の設定が違う・曲が無いときは false
static bool nasListLoad(std::vector<String>& out) {
  File f = FFat.open(NAS_LIST_FILE, "r");
  if (!f) return false;
  std::vector<NasTrack> tracks;
  String source;
  int count = -1;
  bool ok = true;
  while (ok && f.available()) {
    String line = f.readStringUntil('\n');
    if (line.endsWith("\r")) line.remove(line.length() - 1);
    if (line.length() == 0 || line[0] == '#') continue;
    if (line.startsWith("Source=")) {
      source = line.substring(7);
    } else if (line.startsWith("Count=")) {
      count = line.substring(6).toInt();
    } else {
      const int t1 = line.indexOf('\t');
      const int t2 = line.indexOf('\t', t1 + 1);
      const int t3 = line.indexOf('\t', t2 + 1);
      if (t1 < 0 || t2 < 0 || t3 < 0 || (int)tracks.size() >= NAS_MAX_TRACKS) {
        ok = false;
        break;
      }
      NasTrack t;
      t.mtime = strtoul(line.substring(t1 + 1, t2).c_str(), nullptr, 10);
      t.size = strtoul(line.substring(t2 + 1, t3).c_str(), nullptr, 10);
      t.path = line.substring(t3 + 1);
      ok = strtoul(line.substring(0, t1).c_str(), nullptr, 16) == nasTrackHash(t.path, t.mtime);
      tracks.push_back(t);
    }
  }
  f.close();
  if (!ok || count != (int)tracks.size()) {
    Serial.printf("%s is broken. Ignored\n", NAS_LIST_FILE);
    return false;
  }
  if (source != nasSourceKey() || tracks.empty()) return false;
  nasSetHashTable(tracks);
  out.clear();
  for (const NasTrack& t : tracks) out.push_back(t.path);
  Serial.printf("NAS list loaded from %s: %u entries\n", NAS_LIST_FILE, (unsigned)out.size());
  return true;
}

static bool nasListWrite(const std::vector<NasTrack>& tracks) {
  File f = FFat.open(NAS_LIST_TEMP_FILE, "w");
  if (!f) return false;
  String head = "# NAS play list (made by the player; delete this file to rebuild it)\r\n";
  head += "# hash(path+mtime) <TAB> mtime <TAB> size <TAB> path\r\n";
  head += "Source=" + nasSourceKey() + "\r\n";
  head += "Count=" + String((unsigned)tracks.size()) + "\r\n";
  bool ok = f.print(head) == head.length();
  for (size_t i = 0; ok && i < tracks.size(); i++) {
    const NasTrack& t = tracks[i];
    char prefix[40];
    snprintf(prefix, sizeof(prefix), "%08lx\t%lu\t%lu\t", (unsigned long)nasTrackHash(t.path, t.mtime),
             (unsigned long)t.mtime, (unsigned long)t.size);
    const String line = String(prefix) + t.path + "\r\n";
    ok = f.print(line) == line.length();
  }
  f.close();
  if (ok) {
    FFat.remove(NAS_LIST_FILE);
    ok = FFat.rename(NAS_LIST_TEMP_FILE, NAS_LIST_FILE);
  }
  if (!ok) FFat.remove(NAS_LIST_TEMP_FILE);
  return ok;
}

// 列挙した結果を表と比べ、違っていれば保存する。previous はそれまでの一覧（「更新」を数えるために使う）
static void nasListUpdate(const std::vector<NasTrack>& tracks, const std::vector<String>& previous) {
  const bool sameSource = nasHashSource == nasSourceKey();
  const int oldCount = sameSource ? nasHashCount : 0;
  int added = 0, updated = 0;
  for (const NasTrack& t : tracks) {
    if (sameSource && nasHashKnown(nasTrackHash(t.path, t.mtime))) continue;
    if (sameSource && std::find(previous.begin(), previous.end(), t.path) != previous.end()) updated++;
    else added++;
  }
  const int unchanged = (int)tracks.size() - added - updated;
  const int removed = max(oldCount - unchanged - updated, 0);
  if (sameSource && added == 0 && updated == 0 && removed == 0) {
    Serial.println("NAS list unchanged");
    return;
  }
  if (!nasListWrite(tracks)) {  // 表を変えないので、次に列挙したときにもう一度保存する
    Serial.printf("Failed to write %s\n", NAS_LIST_FILE);
    return;
  }
  nasSetHashTable(tracks);
  Serial.printf("NAS list saved: %u entries (added %d, updated %d, removed %d)\n", (unsigned)tracks.size(), added,
                updated, removed);
}

// NASのフォルダを列挙して曲のパスの一覧を作り、前と違っていれば保存する。失敗したら false
static bool nasScanAndSave(std::vector<String>& out, const std::vector<String>& previous) {
  std::vector<NasTrack> tracks;
  if (!nasScan(tracks)) return false;
  nasListUpdate(tracks, previous);
  out.clear();
  out.reserve(tracks.size());
  for (NasTrack& t : tracks) out.push_back(std::move(t.path));  // 複製せずに移す
  return true;
}

#endif  // NAS_LIST_H
