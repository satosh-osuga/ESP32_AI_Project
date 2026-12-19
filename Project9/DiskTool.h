// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DISK_TOOL_H
#define DISK_TOOL_H

// シリアルから使う、FATFS の点検（df）。Project11/DiskTool.h をもとにした（フォーマットは入れていない）。
// 書き込みの途中で再起動すると、どのファイルのものでもない領域が残り、空きが減ったままになる。それを調べるためのもの。
// FATFS は画面や再生のタスクも使う。FatFs の関数は、1回ごとにドライブの排他を取るので、重なっても壊れない。
// ただし、調べている間にほかのタスクがファイルを書き換えると、集計は少しずれる。
// シリアルには、ファイルの名前と大きさだけを出し、中身は出さない。

#include <FFat.h>
#include <ff.h>
#include <vector>
#include "Sftp.h"

static const char* const DISK_DRIVE = "0:";  // FatFs のドライブ番号（マウントしているのは FATFS の1つだけ）

// 空きクラスタを数える。失敗したら false。
// f_getfree は、マウント後の最初の1回だけ FAT を数え、その後は増減を足し引きした値を返すので、値を無効にして毎回数え直させる。
// 無効にするのは、FatFs と同じ排他を取ってから行う。ほかのタスクの書き込みと重なると、空きが 0 と誤って記録され、
// 書き込みが「空き無し」で失敗するおそれがあるため
static bool countFreeClusters(FATFS*& fs, DWORD& freeClusters) {
  if (f_getfree(DISK_DRIVE, &freeClusters, &fs) != FR_OK) return false;
  const int volume = fs->ldrv;
  if (!ff_mutex_take(volume)) return false;
  fs->free_clst = 0xFFFFFFFF;
  ff_mutex_give(volume);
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

#endif  // DISK_TOOL_H
