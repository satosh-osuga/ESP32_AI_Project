// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DISK_TOOL_H
#define DISK_TOOL_H

// シリアルから使う、FATFS の点検（df）とフォーマット（format yes）。
// 書き込みの途中で再起動すると、どのファイルのものでもない領域が残り、空きが減ったままになる。それを調べて、消すためのもの。
// FATFS を使うのは loop() のタスクだけ（天気・地震情報の取得タスクは使わない）という前提で作ってある。
// シリアルには、ファイルの名前と大きさだけを出し、中身は出さない。

#include <FFat.h>
#include <ff.h>
#include <vector>
#include "SftpServer.h"

static const char* const DISK_DRIVE = "0:";  // FatFs のドライブ番号（マウントしているのは FATFS の1つだけ）

// 空きクラスタを数える。失敗したら false。
// f_getfree は、マウント後の最初の1回だけ FAT を数え、その後は増減を足し引きした値を返すので、値を無効にして毎回数え直させる
static bool countFreeClusters(FATFS*& fs, DWORD& freeClusters) {
  if (f_getfree(DISK_DRIVE, &freeClusters, &fs) != FR_OK) return false;
  fs->free_clst = 0xFFFFFFFF;
  return f_getfree(DISK_DRIVE, &freeClusters, &fs) == FR_OK;
}

// フォルダの中を順に調べてファイルの一覧を出し、ファイルとフォルダが使うクラスタの数を数える。途中で失敗したら false
static bool listFiles(const FATFS* fs, uint32_t clusterBytes, uint32_t& clusters) {
  static FILINFO info;
  std::vector<String> folders = { "" };  // これから調べるフォルダ（"" は一番上）
  int files = 0;
  bool ok = true;
  clusters = 0;
  for (size_t i = 0; i < folders.size(); i++) {
    const String folder = folders[i];
    FF_DIR dir;
    if (f_opendir(&dir, (DISK_DRIVE + folder + "/").c_str()) != FR_OK) {
      Serial.printf("df: cannot open %s/\n", folder.c_str());
      ok = false;
      continue;
    }
    FRESULT result;
    while ((result = f_readdir(&dir, &info)) == FR_OK && info.fname[0] != '\0') {
      const String path = folder + "/" + info.fname;
      if (info.fattrib & AM_DIR) {
        folders.push_back(path);
        Serial.printf("  %10s  %s/\n", "-", path.c_str());
      } else {
        files++;
        clusters += (info.fsize + clusterBytes - 1) / clusterBytes;
        Serial.printf("  %10lu  %s\n", (unsigned long)info.fsize, path.c_str());
      }
    }
    if (result != FR_OK) {
      Serial.printf("df: cannot read %s/ (%d)\n", folder.c_str(), (int)result);
      ok = false;
    }
    // フォルダ自身の大きさは、読み終えた位置から求める。一番上のフォルダは、FAT12/16 では専用の領域にあるので数えない
    if (folder.length() > 0 || fs->fs_type == FS_FAT32) clusters += dir.dptr / clusterBytes + 1;
    f_closedir(&dir);
  }
  Serial.printf("df: %d files, %u folders\n", files, (unsigned)folders.size() - 1);
  return ok;
}

// df：容量とファイルの一覧を出し、持ち主の無い領域の目安を計算する
static void printDiskUsage() {
  sftpFlushFiles();  // 転送中のファイルは、書き出すまで大きさが記録されない
  FATFS* fs = nullptr;
  DWORD freeClusters = 0;
  if (FFat.totalBytes() == 0 || !countFreeClusters(fs, freeClusters)) {
    Serial.println("df: FATFS is not available");
    return;
  }
  const uint32_t clusterBytes = (uint32_t)fs->csize * CONFIG_WL_SECTOR_SIZE;
  const uint32_t total = fs->n_fatent - 2, used = total - freeClusters;
  Serial.printf("df: total %lu, used %lu, free %lu bytes (cluster %lu)\n", (unsigned long)(total * clusterBytes),
                (unsigned long)(used * clusterBytes), (unsigned long)(freeClusters * clusterBytes), (unsigned long)clusterBytes);

  uint32_t owned = 0;
  const bool ok = listFiles(fs, clusterBytes, owned);
  Serial.printf("df: files and folders occupy %lu bytes\n", (unsigned long)(owned * clusterBytes));
  if (!ok) Serial.println("df: the list is incomplete, so the next value is not reliable");
  Serial.printf("df: not owned by any file: %ld bytes\n", ((long)used - (long)owned) * (long)clusterBytes);
}

// format yes：FATFS のファイルをすべて消して、再起動する。ipconfig.txt と locations.txt は、起動時に初期値で作り直される
static void formatDisk() {
  Serial.println("format: closing SFTP connections");
  closeSftpSessions();  // 開いているファイルも閉じる
  FFat.end();
  Serial.println("format: formatting");
  const unsigned long startMs = millis();
  const bool formatted = FFat.format();  // 管理領域だけを書き直すので、短い時間で終わる
  const bool mounted = FFat.begin(false);
  Serial.printf("format: %s in %lu ms, mount %s\n", formatted ? "OK" : "FAILED", millis() - startMs, mounted ? "OK" : "FAILED");
  if (mounted) printDiskUsage();
  FFat.end();
  Serial.println("format: restarting");
  Serial.flush();
  delay(500);  // USB のシリアルに、最後の行が届くのを待つ
  ESP.restart();
}

#endif  // DISK_TOOL_H
