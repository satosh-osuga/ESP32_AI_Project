// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SFTP_H
#define SFTP_H

// SFTP v3 サブシステム（FATFS上のファイル操作）
#include <FFat.h>
#include <utime.h>
#include <time.h>
#include "SshServer.h"
#include "Activity.h"
#include "TransferState.h"
#include "TransferPause.h"

#define FFAT_MOUNT_POINT "/ffat"

enum {
  FXP_INIT = 1, FXP_VERSION = 2, FXP_OPEN = 3, FXP_CLOSE = 4, FXP_READ = 5, FXP_WRITE = 6,
  FXP_LSTAT = 7, FXP_FSTAT = 8, FXP_SETSTAT = 9, FXP_FSETSTAT = 10, FXP_OPENDIR = 11,
  FXP_READDIR = 12, FXP_REMOVE = 13, FXP_MKDIR = 14, FXP_RMDIR = 15, FXP_REALPATH = 16,
  FXP_STAT = 17, FXP_RENAME = 18, FXP_READLINK = 19, FXP_SYMLINK = 20,
  FXP_STATUS = 101, FXP_HANDLE = 102, FXP_DATA = 103, FXP_NAME = 104, FXP_ATTRS = 105
};
enum { FX_OK = 0, FX_EOF = 1, FX_NO_SUCH_FILE = 2, FX_PERMISSION_DENIED = 3, FX_FAILURE = 4, FX_BAD_MESSAGE = 5, FX_OP_UNSUPPORTED = 8 };
enum { FXF_READ = 1, FXF_WRITE = 2, FXF_APPEND = 4, FXF_CREAT = 8, FXF_TRUNC = 0x10, FXF_EXCL = 0x20 };
enum { ATTR_SIZE = 1, ATTR_UIDGID = 2, ATTR_PERMS = 4, ATTR_TIME = 8, ATTR_EXT = 0x80000000u };

static const size_t SFTP_MAX_PACKET = 40000;
static const size_t SFTP_READ_MAX = 32768;
static const size_t SFTP_OUT_CAP = SFTP_READ_MAX + 64;
static const size_t SFTP_WRITE_CHUNK = 8192;     // ファイルに続けて書く大きさ（バイト）。これごとに、次の時間だけ待つ
static const uint32_t SFTP_WRITE_REST_MS = 10;   // 書き込みの後に、CPU0 を休ませる時間（無いと、大きなファイルの転送中に監視で再起動する）
static const int SFTP_MAX_HANDLES = 8;
static const int SFTP_MAX_SESSIONS = 2;  // 同時接続数（WinSCPは、編集したファイルの保存に2本目の接続を使う）

struct SftpHandle {
  bool used = false;
  bool isDir = false;
  File file;
  String path;
  TransferFile transfer;  // 転送の進み具合（画面の進捗バー用）
};

// 開いているファイル・フォルダの表は接続ごとに持つ。sftpHandles は処理中の接続の表を指す。
// 応答用バッファは、メインループで1接続ずつ処理するので共用する
static SftpHandle sftpHandleSets[SFTP_MAX_SESSIONS][SFTP_MAX_HANDLES];
static SftpHandle* sftpHandles = sftpHandleSets[0];
static uint8_t* sftpOut = nullptr;

// 応答用バッファを確保
static bool sftpInit() {
  sftpOut = (uint8_t*)sshAlloc(SFTP_OUT_CAP);
  return sftpOut != nullptr;
}

// 接続 slot が開いているハンドルをすべて閉じる
static void sftpReset(int slot) {
  SftpHandle* set = sftpHandleSets[slot];
  for (int i = 0; i < SFTP_MAX_HANDLES; i++) {
    if (set[i].used) set[i].file.close();
    transferFailed(set[i].transfer);
    set[i] = SftpHandle();
  }
}

// 開いているファイルの、書き込んだ内容と大きさを確定する
static void sftpFlushFiles() {
  for (auto& set : sftpHandleSets) {
    for (SftpHandle& h : set) {
      if (h.used && !h.isDir) h.file.flush();
    }
  }
}

// ほかの接続がこのファイルを開いているか（同じファイルを2つの接続から書き換えると壊れるので、断る）
static bool sftpUsedByOther(const String& path) {
  for (int s = 0; s < SFTP_MAX_SESSIONS; s++) {
    if (sftpHandleSets[s] == sftpHandles) continue;
    for (int i = 0; i < SFTP_MAX_HANDLES; i++) {
      const SftpHandle& h = sftpHandleSets[s][i];
      if (h.used && !h.isDir && h.path == path) return true;
    }
  }
  return false;
}

// ========== パス操作 ==========
// パスを正規化（"." ".." と重複スラッシュの除去）
static String sftpNormalize(const String& path) {
  String out = "";
  int i = 0, n = path.length();
  while (i <= n) {
    int j = path.indexOf('/', i);
    if (j < 0) j = n;
    String seg = path.substring(i, j);
    if (seg == "..") {
      int k = out.lastIndexOf('/');
      out = (k > 0) ? out.substring(0, k) : "";
    } else if (seg.length() > 0 && seg != ".") {
      out += "/" + seg;
    }
    i = j + 1;
  }
  return out.length() > 0 ? out : "/";
}

// パスの末尾の名前だけを返す
static String sftpBaseName(const char* name) {
  String s(name);
  int k = s.lastIndexOf('/');
  return (k < 0) ? s : s.substring(k + 1);
}

// ========== ファイル情報 ==========
struct SftpStat {
  bool isDir;
  uint64_t size;
  time_t mtime;
};

// ファイル・フォルダの種別、サイズ、更新日時を取得
static bool sftpStat(const String& path, SftpStat& st) {
  File f = FFat.open(path.c_str(), "r");
  if (!f) {
    if (path == "/") {
      st = {true, 0, time(nullptr)};
      return true;
    }
    return false;
  }
  st.isDir = f.isDirectory();
  st.size = st.isDir ? 0 : f.size();
  st.mtime = f.getLastWrite();
  f.close();
  if (st.mtime <= 0) st.mtime = time(nullptr);
  return true;
}

// SFTP属性（サイズ・権限・日時）を書き込む
static void putAttrs(Wr& w, bool isDir, uint64_t size, time_t mtime) {
  w.u32(ATTR_SIZE | ATTR_UIDGID | ATTR_PERMS | ATTR_TIME);
  w.u64(size);
  w.u32(0);
  w.u32(0);
  w.u32(isDir ? 040755 : 0100644);
  w.u32((uint32_t)mtime);
  w.u32((uint32_t)mtime);
}

// 一覧用の ls -l 形式の文字列を作る
static String sftpLongName(const String& name, bool isDir, uint64_t size, time_t mtime) {
  static const char* MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  struct tm t;
  localtime_r(&mtime, &t);
  char buf[96];
  snprintf(buf, sizeof(buf), "%s 1 owner group %10lu %s %2d %04d ", isDir ? "drwxr-xr-x" : "-rw-r--r--",
           (unsigned long)size, MON[t.tm_mon % 12], t.tm_mday, t.tm_year + 1900);
  return String(buf) + name;
}

// ========== 応答 ==========
// SFTPパケットの長さを確定してチャネルへ送信
static bool sftpSend(SshSession& s, Wr& w) {
  if (w.err) return false;
  w.patchU32(0, (uint32_t)(w.n - 4));
  return s.sendChannelData(w.p, w.n);
}

// STATUS応答を送る
static bool sftpStatus(SshSession& s, uint32_t id, uint32_t code, const char* msg = "") {
  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32(0);
  w.u8(FXP_STATUS);
  w.u32(id);
  w.u32(code);
  w.str(msg);
  w.str("en");
  return sftpSend(s, w);
}

// FS操作の失敗理由からステータスコードを選ぶ
static bool sftpFsError(SshSession& s, uint32_t id, const String& path) {
  SftpStat st;
  return sftpStatus(s, id, sftpStat(path, st) ? FX_FAILURE : FX_NO_SUCH_FILE);
}

// HANDLE応答を送る
static bool sftpHandleReply(SshSession& s, uint32_t id, int idx) {
  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32(0);
  w.u8(FXP_HANDLE);
  w.u32(id);
  w.u32(4);
  w.u32((uint32_t)idx);
  return sftpSend(s, w);
}

// 空きハンドルの番号を返す（無ければ-1）
static int sftpAllocHandle() {
  for (int i = 0; i < SFTP_MAX_HANDLES; i++) {
    if (!sftpHandles[i].used) return i;
  }
  return -1;
}

// 要求内のハンドルから有効なハンドル情報を引く
static SftpHandle* sftpFindHandle(Rd& r) {
  size_t len;
  const uint8_t* h = r.str(len);
  if (r.err || len != 4) return nullptr;
  uint32_t idx = ((uint32_t)h[0] << 24) | ((uint32_t)h[1] << 16) | ((uint32_t)h[2] << 8) | h[3];
  if (idx >= SFTP_MAX_HANDLES || !sftpHandles[idx].used) return nullptr;
  return &sftpHandles[idx];
}

// 属性を読み飛ばしつつ、更新日時があれば返す
static bool sftpParseAttrs(Rd& r, bool& hasMtime, time_t& mtime) {
  hasMtime = false;
  uint32_t flags = r.u32();
  if (flags & ATTR_SIZE) r.u64();
  if (flags & ATTR_UIDGID) { r.u32(); r.u32(); }
  if (flags & ATTR_PERMS) r.u32();
  if (flags & ATTR_TIME) {
    r.u32();
    mtime = (time_t)r.u32();
    hasMtime = true;
  }
  if (flags & ATTR_EXT) {
    uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && !r.err; i++) {
      size_t l;
      r.str(l);
      r.str(l);
    }
  }
  return !r.err;
}

// 更新日時を設定（非対応なら無視）
static void sftpSetMtime(const String& path, time_t t) {
  struct utimbuf times = {t, t};
  utime((String(FFAT_MOUNT_POINT) + path).c_str(), &times);  // FATは2秒精度。非対応でも無視する
}

// ========== 各要求の処理 ==========
// OPEN：フラグに応じたモードでファイルを開く
static bool sftpOpen(SshSession& s, uint32_t id, Rd& r) {
  String path = sftpNormalize(r.strS());
  uint32_t pflags = r.u32();
  if (r.err) return sftpStatus(s, id, FX_BAD_MESSAGE);
  const uint32_t attrs = r.u32();
  const uint64_t sentSize = (attrs & ATTR_SIZE) ? r.u64() : 0;
  const bool hasSentSize = !r.err && (attrs & ATTR_SIZE);  // 属性が無くても、開くことはできる

  SftpStat st;
  bool exists = sftpStat(path, st);
  if (exists && st.isDir) return sftpStatus(s, id, FX_FAILURE, "Is a directory");

  bool write = pflags & (FXF_WRITE | FXF_APPEND);
  const char* mode;
  if (!write) {
    if (!exists) return sftpStatus(s, id, FX_NO_SUCH_FILE);
    mode = "r";
  } else {
    if (!exists && !(pflags & FXF_CREAT)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
    if (exists && (pflags & FXF_CREAT) && (pflags & FXF_EXCL)) return sftpStatus(s, id, FX_FAILURE, "File exists");
    if (pflags & FXF_APPEND) mode = "a";
    else if (!exists || (pflags & FXF_TRUNC)) mode = "w";
    else mode = "r+";
  }

  if (write && sftpUsedByOther(path)) return sftpStatus(s, id, FX_FAILURE, "File is in use by another connection");

  int idx = sftpAllocHandle();
  if (idx < 0) return sftpStatus(s, id, FX_FAILURE, "Too many open files");
  File f = FFat.open(path.c_str(), mode);
  if (!f) return sftpStatus(s, id, FX_FAILURE, "Cannot open file");
  sftpHandles[idx].used = true;
  sftpHandles[idx].isDir = false;
  sftpHandles[idx].file = f;
  sftpHandles[idx].path = path;
  sftpHandles[idx].transfer = transferOpened(write, write ? hasSentSize : true, write ? sentSize : st.size);
  return sftpHandleReply(s, id, idx);
}

// OPENDIR：フォルダを開く
static bool sftpOpenDir(SshSession& s, uint32_t id, Rd& r) {
  String path = sftpNormalize(r.strS());
  if (r.err) return sftpStatus(s, id, FX_BAD_MESSAGE);
  SftpStat st;
  if (!sftpStat(path, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
  if (!st.isDir) return sftpStatus(s, id, FX_FAILURE, "Not a directory");
  int idx = sftpAllocHandle();
  if (idx < 0) return sftpStatus(s, id, FX_FAILURE, "Too many open files");
  File d = FFat.open(path.c_str(), "r");
  if (!d) return sftpStatus(s, id, FX_FAILURE);
  sftpHandles[idx].used = true;
  sftpHandles[idx].isDir = true;
  sftpHandles[idx].file = d;
  sftpHandles[idx].path = path;
  return sftpHandleReply(s, id, idx);
}

// READDIR：フォルダ内の項目を最大64件ずつ返す
static bool sftpReadDir(SshSession& s, uint32_t id, Rd& r) {
  SftpHandle* h = sftpFindHandle(r);
  if (!h || !h->isDir) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");

  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32(0);
  w.u8(FXP_NAME);
  w.u32(id);
  size_t countAt = w.n;
  w.u32(0);
  uint32_t count = 0;
  while (count < 64 && w.n < SFTP_OUT_CAP - 600) {
    File e = h->file.openNextFile();
    if (!e) break;
    String name = sftpBaseName(e.name());
    bool isDir = e.isDirectory();
    uint64_t size = isDir ? 0 : e.size();
    time_t mt = e.getLastWrite();
    e.close();
    if (mt <= 0) mt = time(nullptr);
    w.str(name.c_str());
    w.str(sftpLongName(name, isDir, size, mt).c_str());
    putAttrs(w, isDir, size, mt);
    count++;
  }
  if (count == 0) return sftpStatus(s, id, FX_EOF);
  w.patchU32(countAt, count);
  return sftpSend(s, w);
}

// READ：指定位置から読み出して返す
static bool sftpRead(SshSession& s, uint32_t id, Rd& r) {
  SftpHandle* h = sftpFindHandle(r);
  uint64_t off = r.u64();
  uint32_t len = r.u32();
  if (!h || h->isDir || r.err) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");
  if (len > SFTP_READ_MAX) len = SFTP_READ_MAX;
  // 要求の大きさは、ファイルの終わりを超えることがある。小さいファイルで再生を止めないように、終わりまでで判定する
  const uint64_t end = off + len;
  transferPauseBegin(h->transfer, h->transfer.sized ? min(end, (uint64_t)h->transfer.total) : end);

  if (h->file.position() != off && !h->file.seek((uint32_t)off)) return sftpStatus(s, id, FX_EOF);
  const size_t hdr = 13;
  size_t n = h->file.read(sftpOut + hdr, len);
  if (n == 0) return sftpStatus(s, id, FX_EOF);

  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32((uint32_t)(9 + n));
  w.u8(FXP_DATA);
  w.u32(id);
  w.u32((uint32_t)n);
  w.n = hdr + n;
  if (!s.sendChannelData(sftpOut, w.n)) return false;
  transferMoved(h->transfer, off + n);
  transferPauseEnd();
  return true;
}

// WRITE：指定位置へ書き込む。
// フラッシュの消去と書き込みの間は、CPU0 も止められる。続けて書くと CPU0 のアイドルタスクが動けず、
// 監視（タスクウォッチドッグ）で再起動するので、小さく分けて書き、そのたびに待つ
static bool sftpWrite(SshSession& s, uint32_t id, Rd& r) {
  SftpHandle* h = sftpFindHandle(r);
  uint64_t off = r.u64();
  size_t len;
  const uint8_t* data = r.str(len);
  if (!h || h->isDir || r.err) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");

  transferPauseBegin(h->transfer, off + len);
  if (h->file.position() != off && !h->file.seek((uint32_t)off)) return sftpStatus(s, id, FX_FAILURE, "Seek failed");
  for (size_t done = 0; done < len;) {
    const size_t n = min(len - done, SFTP_WRITE_CHUNK);
    if (h->file.write(data + done, n) != n) {
      transferFailed(h->transfer);
      return sftpStatus(s, id, FX_FAILURE, "Write failed (disk full?)");
    }
    done += n;
    delay(SFTP_WRITE_REST_MS);
  }
  transferMoved(h->transfer, off + len);
  transferPauseEnd();
  return sftpStatus(s, id, FX_OK);
}

// STAT系：ATTRS応答を返す
static bool sftpStatReply(SshSession& s, uint32_t id, const String& path) {
  SftpStat st;
  if (!sftpStat(path, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32(0);
  w.u8(FXP_ATTRS);
  w.u32(id);
  putAttrs(w, st.isDir, st.size, st.mtime);
  return sftpSend(s, w);
}

// REALPATH：正規化したパスを返す
static bool sftpRealPath(SshSession& s, uint32_t id, Rd& r) {
  String path = sftpNormalize(r.strS());
  if (r.err) return sftpStatus(s, id, FX_BAD_MESSAGE);
  Wr w(sftpOut, SFTP_OUT_CAP);
  w.u32(0);
  w.u8(FXP_NAME);
  w.u32(id);
  w.u32(1);
  w.str(path.c_str());
  w.str(path.c_str());
  w.u32(0);  // 属性なし
  return sftpSend(s, w);
}

// SFTP要求1件を種別ごとに処理
static bool sftpProcess(SshSession& s, const uint8_t* d, size_t n) {
  Rd r(d, n);
  uint8_t type = r.u8();

  if (type == FXP_INIT) {
    Wr w(sftpOut, SFTP_OUT_CAP);
    w.u32(0);
    w.u8(FXP_VERSION);
    w.u32(3);
    return sftpSend(s, w);
  }

  uint32_t id = r.u32();
  if (r.err) return sftpStatus(s, 0, FX_BAD_MESSAGE);

  switch (type) {
    case FXP_OPEN: return sftpOpen(s, id, r);
    case FXP_CLOSE: {
      SftpHandle* h = sftpFindHandle(r);
      if (!h) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");
      h->file.close();
      transferClosed(h->transfer);
      *h = SftpHandle();
      return sftpStatus(s, id, FX_OK);
    }
    case FXP_READ: return sftpRead(s, id, r);
    case FXP_WRITE: return sftpWrite(s, id, r);
    case FXP_LSTAT:
    case FXP_STAT: {
      String path = sftpNormalize(r.strS());
      if (r.err) return sftpStatus(s, id, FX_BAD_MESSAGE);
      return sftpStatReply(s, id, path);
    }
    case FXP_FSTAT: {
      SftpHandle* h = sftpFindHandle(r);
      if (!h) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");
      if (!h->isDir) h->file.flush();
      return sftpStatReply(s, id, h->path);
    }
    case FXP_SETSTAT:
    case FXP_FSETSTAT: {
      String path;
      if (type == FXP_SETSTAT) {
        path = sftpNormalize(r.strS());
      } else {
        SftpHandle* h = sftpFindHandle(r);
        if (!h) return sftpStatus(s, id, FX_FAILURE, "Invalid handle");
        if (!h->isDir) h->file.flush();
        path = h->path;
      }
      bool hasMtime;
      time_t mt = 0;
      if (!sftpParseAttrs(r, hasMtime, mt)) return sftpStatus(s, id, FX_BAD_MESSAGE);
      SftpStat st;
      if (!sftpStat(path, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
      if (hasMtime) sftpSetMtime(path, mt);
      return sftpStatus(s, id, FX_OK);  // パーミッション等はFATに無いため無視
    }
    case FXP_OPENDIR: return sftpOpenDir(s, id, r);
    case FXP_READDIR: return sftpReadDir(s, id, r);
    case FXP_REMOVE: {
      String path = sftpNormalize(r.strS());
      SftpStat st;
      if (!sftpStat(path, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
      if (sftpUsedByOther(path)) return sftpStatus(s, id, FX_FAILURE, "File is in use by another connection");
      if (st.isDir || !FFat.remove(path.c_str())) return sftpStatus(s, id, FX_FAILURE);
      return sftpStatus(s, id, FX_OK);
    }
    case FXP_MKDIR: {
      String path = sftpNormalize(r.strS());
      SftpStat st;
      if (sftpStat(path, st)) return sftpStatus(s, id, FX_FAILURE, "Already exists");
      if (!FFat.mkdir(path.c_str())) return sftpStatus(s, id, FX_FAILURE);
      return sftpStatus(s, id, FX_OK);
    }
    case FXP_RMDIR: {
      String path = sftpNormalize(r.strS());
      SftpStat st;
      if (!sftpStat(path, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
      if (path == "/" || !st.isDir || !FFat.rmdir(path.c_str())) return sftpStatus(s, id, FX_FAILURE, "Not empty?");
      return sftpStatus(s, id, FX_OK);
    }
    case FXP_REALPATH: return sftpRealPath(s, id, r);
    case FXP_RENAME: {
      String from = sftpNormalize(r.strS());
      String to = sftpNormalize(r.strS());
      if (r.err) return sftpStatus(s, id, FX_BAD_MESSAGE);
      SftpStat st;
      if (!sftpStat(from, st)) return sftpStatus(s, id, FX_NO_SUCH_FILE);
      if (sftpStat(to, st)) return sftpStatus(s, id, FX_FAILURE, "Destination exists");
      if (sftpUsedByOther(from)) return sftpStatus(s, id, FX_FAILURE, "File is in use by another connection");
      if (!FFat.rename(from.c_str(), to.c_str())) return sftpFsError(s, id, from);
      return sftpStatus(s, id, FX_OK);
    }
    default:
      return sftpStatus(s, id, FX_OP_UNSUPPORTED, "Unsupported operation");
  }
}

// 接続 slot のチャネルに溜まったSFTPパケットを順に処理する
static void sftpPump(SshSession& s, int slot) {
  if (!s.channelOpen()) return;
  sftpHandles = sftpHandleSets[slot];
  while (s.active() && s.chLen >= 4) {
    uint32_t len = ((uint32_t)s.chBuf[0] << 24) | ((uint32_t)s.chBuf[1] << 16) | ((uint32_t)s.chBuf[2] << 8) | s.chBuf[3];
    if (len == 0 || len > SFTP_MAX_PACKET || len + 4 > s.chCapacity()) {
      Serial.println("SFTP: invalid packet length");
      s.disconnect(2, "Protocol error");
      return;
    }
    if (s.chLen < 4 + (size_t)len) break;
    activityNote();  // ファイルの操作や転送がある間は、自動スリープしない（接続しているだけなら、する）
    bool ok = sftpProcess(s, s.chBuf + 4, len);
    s.consume(4 + (size_t)len);
    if (!ok) return;
  }
}

#endif  // SFTP_H
