// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef NAS_SMB_H
#define NAS_SMB_H

// NASの共有フォルダ（SMB2/3）：設定ファイル、接続、フォルダ内のMP3の列挙、ファイルの読み出し。
// SMBは src/libsmb2/（LGPL-2.1）を使う。libsmb2はスレッドセーフではないので、
// このファイルの接続・列挙・読み出しはすべて再生タスクから呼ぶこと。
// 列挙の途中で通信が途切れたときは、一部しか列挙できていないので、全体を失敗にする（nasScan が false を返し、
// 呼び出し側は今の一覧を使い続けて、保存済みの一覧も書き換えない）。サーバーがエラーを返したサブフォルダーは飛ばして続ける。

#include <FFat.h>
#include <fcntl.h>
#include <sys/poll.h>
#include <vector>
#include <algorithm>
#include "src/libsmb2/smb2.h"
#include "src/libsmb2/libsmb2.h"
#include "config.h"
#include "Source.h"

struct NasConfig {
  String server, share, folder, user, password;
  bool dlna = false;                     // TYPE=DLNA
  String dlnaUrl, dlnaName, dlnaFolder;  // DLNA_URL、DLNA_NAME、DLNA_FOLDER
  int dlnaMaxFolders = 0;                // DLNA_MAX_FOLDERS：曲があるフォルダーの数の上限（0：制限なし）
  bool playlistOnly = false;             // TYPE=PLAYLIST：SERVER/SHARE があっても playlist.txt を使う
  bool enabled() const { return !playlistOnly && (dlna || (server.length() > 0 && share.length() > 0)); }
};

static NasConfig nasConfig;
static struct smb2_context* nasCtx = nullptr;
static String nasLastError;  // 再生タスク内でのみ使う
static volatile int nasFailCount = 0;  // 連続して失敗した回数（成功で0に戻る。LED表示でも参照する）

// ========== 設定ファイル（NAS_CONFIG_FILE） ==========
// 無ければ config.h の初期値で作成する
static bool ensureNasConfigFile() {
  if (FFat.exists(NAS_CONFIG_FILE)) return true;
  Serial.printf("%s not found. Creating with default values\n", NAS_CONFIG_FILE);
  File f = FFat.open(NAS_CONFIG_FILE, "w");
  if (!f) return false;
  f.print("# NAS settings. Upload via SFTP: reloaded automatically.\r\n");
  f.print("# TYPE = SMB (default), DLNA (MiniDLNA etc.) or PLAYLIST (use playlist.txt; SERVER/SHARE are ignored)\r\n");
  f.print("TYPE=SMB\r\n");
  f.print("# If SERVER and SHARE are set, all MP3, FLAC, AAC and M4A files under FOLDER are played (playlist.txt is not used).\r\n");
  f.print("# SERVER = IP address of the NAS, SHARE = share name, FOLDER = path inside the share (empty = whole share)\r\n");
  f.print("SERVER=" + String(NAS_SERVER) + "\r\n");
  f.print("SHARE=" + String(NAS_SHARE) + "\r\n");
  f.print("FOLDER=" + String(NAS_FOLDER) + "\r\n");
  f.print("USER=" + String(NAS_USER) + "\r\n");
  f.print("PASSWORD=" + String(NAS_PASSWORD) + "\r\n");
  f.print("# DLNA (TYPE=DLNA): DLNA_URL = http://ip:8200/rootDesc.xml (empty: use SERVER with port 8200, or search by DLNA_NAME)\r\n");
  f.print("# DLNA_NAME = part of the server name for the search, DLNA_FOLDER = container path (empty: Music/Folders)\r\n");
  f.print("DLNA_URL=\r\n");
  f.print("DLNA_NAME=\r\n");
  f.print("DLNA_FOLDER=\r\n");
  f.print("# DLNA_MAX_FOLDERS = max number of folders that contain audio files (0 = no limit)\r\n");
  f.print("DLNA_MAX_FOLDERS=0\r\n");
  f.close();
  return true;
}

static void loadNasConfig() {
  NasConfig c;
  File f = FFat.open(NAS_CONFIG_FILE, "r");
  while (f && f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.startsWith("\xEF\xBB\xBF")) line = line.substring(3);  // BOM
    int eq = line.indexOf('=');
    if (line.length() == 0 || line[0] == '#' || eq < 1) continue;
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    key.toUpperCase();
    val.trim();
    if (key == "SERVER") c.server = val;
    else if (key == "SHARE") c.share = val;
    else if (key == "FOLDER") c.folder = val;
    else if (key == "USER") c.user = val;
    else if (key == "PASSWORD") c.password = val;
    else if (key == "TYPE") {
      c.dlna = val.equalsIgnoreCase("DLNA");
      c.playlistOnly = val.equalsIgnoreCase("PLAYLIST");
    }
    else if (key == "DLNA_URL") c.dlnaUrl = val;
    else if (key == "DLNA_NAME") c.dlnaName = val;
    else if (key == "DLNA_FOLDER") c.dlnaFolder = val;
    else if (key == "DLNA_MAX_FOLDERS") c.dlnaMaxFolders = max((int)val.toInt(), 0);
  }
  if (f) f.close();
  // フォルダは "a/b" の形にそろえる
  c.folder.replace('\\', '/');
  while (c.folder.startsWith("/")) c.folder.remove(0, 1);
  while (c.folder.endsWith("/")) c.folder.remove(c.folder.length() - 1);
  c.dlnaFolder.replace('\\', '/');
  while (c.dlnaFolder.startsWith("/")) c.dlnaFolder.remove(0, 1);
  while (c.dlnaFolder.endsWith("/")) c.dlnaFolder.remove(c.dlnaFolder.length() - 1);
  nasConfig = c;
}

// ========== 接続 ==========
// 接続を破棄する（開いているファイル・フォルダも解放される）
static void nasDisconnect() {
  if (!nasCtx) return;
  smb2_destroy_context(nasCtx);
  nasCtx = nullptr;
}

static bool nasConnect() {
  if (nasCtx) return true;
  nasCtx = smb2_init_context();
  if (!nasCtx) {
    nasLastError = "SMB: out of memory";
    return false;
  }
  const char* user = nasConfig.user.length() ? nasConfig.user.c_str() : "guest";
  smb2_set_user(nasCtx, user);
  if (nasConfig.password.length()) smb2_set_password(nasCtx, nasConfig.password.c_str());
  smb2_set_security_mode(nasCtx, SMB2_NEGOTIATE_SIGNING_ENABLED);
  smb2_set_timeout(nasCtx, NAS_TIMEOUT_S);
  if (smb2_connect_share(nasCtx, nasConfig.server.c_str(), nasConfig.share.c_str(), user) != 0) {
    nasLastError = String("SMB connect failed: ") + smb2_get_error(nasCtx);
    nasLastError.trim();
    nasFailCount = nasFailCount + 1;
    Serial.printf("%s (failure %d)\n", nasLastError.c_str(), nasFailCount);
    nasDisconnect();
    return false;
  }
  Serial.printf("SMB connected: //%s/%s\n", nasConfig.server.c_str(), nasConfig.share.c_str());
  return true;
}

// ========== フォルダの列挙 ==========
struct NasTrack {
  String path;     // 共有内のパス
  uint32_t mtime;  // 更新日時（UNIX時間・秒）
  uint32_t size;   // サイズ（バイト）
};

// 一覧の項目：SMBは共有内のパス、DLNAは「表示用のパス<TAB>URL」、playlist.txt は URL
static String entryLabel(const String& e) {
  int t = e.indexOf('\t');
  return t < 0 ? e : e.substring(0, t);
}
static String entryUrl(const String& e) {
  int t = e.indexOf('\t');
  return t < 0 ? e : e.substring(t + 1);
}

// 再生できる拡張子の長さ（.mp3 .flac .aac .m4a）。該当しなければ 0
static int audioExtensionLength(const char* name) {
  const size_t n = strlen(name);
  if (n > 4 && (strcasecmp(name + n - 4, ".mp3") == 0 || strcasecmp(name + n - 4, ".aac") == 0 ||
                strcasecmp(name + n - 4, ".m4a") == 0)) return 4;
  if (n > 5 && strcasecmp(name + n - 5, ".flac") == 0) return 5;
  return 0;
}

// 曲名の表示用に、拡張子を取る
static void stripAudioExtension(String& name) {
  const int ext = audioExtensionLength(name.c_str());
  if (ext) name = name.substring(0, name.length() - ext);
}

static bool isAudioFile(const char* name) {
  return audioExtensionLength(name) > 0;
}

// 隠しファイルと、NASが作る管理用フォルダ（Synology/QNAP/Windows）は除く
static bool isSkipped(const char* name) {
  return name[0] == '.' || name[0] == '@' || name[0] == '#' || name[0] == '$';
}

// opendir が失敗した理由が「通信の失敗」か（サーバーが応答しなかった、切れた、時間切れ）
// 「そのフォルダーを読めない」（サーバーがエラーを返した：権限なし、見つからない 等）かを調べる。
// libsmb2 は、サーバーから状態が返ったときだけ nterror に入れる。呼ぶ前に smb2_set_error(ctx, "") で 0 に戻しておくこと
static bool smbIsCommFailure() {
  if ((int)smb2_get_fd(nasCtx) < 0) return true;  // 接続が閉じている（無効なソケットは -1）
  const uint32_t nt = (uint32_t)smb2_get_nterror(nasCtx);
  switch (nt) {
    case 0:  // サーバーの応答が無い（受信の失敗、待ち時間切れ、内部のエラー）
    case SMB2_STATUS_SHUTDOWN:
    case SMB2_STATUS_CANCELLED:
    case SMB2_STATUS_IO_TIMEOUT:
    case SMB2_STATUS_NO_MEMORY:
    case SMB2_STATUS_USER_SESSION_DELETED:
    case SMB2_STATUS_NETWORK_NAME_DELETED:
    case SMB2_STATUS_NETWORK_UNREACHABLE:
    case SMB2_STATUS_HOST_UNREACHABLE:
    case SMB2_STATUS_CONNECTION_DISCONNECTED:
    case SMB2_STATUS_CONNECTION_RESET:
    case SMB2_STATUS_CONNECTION_ABORTED:
    case SMB2_STATUS_CONNECTION_INVALID:
      return true;
    default:
      return false;
  }
}

enum ScanResult { SCAN_OK, SCAN_SKIPPED, SCAN_COMM_FAILED };  // SCAN_SKIPPED：読めないフォルダー（飛ばす）

static ScanResult scanDir(const String& path, int depth, std::vector<NasTrack>& out) {
  smb2_set_error(nasCtx, "");  // nterror を 0 に戻す（通信の失敗とサーバーのエラーを見分けるため）
  struct smb2dir* dir = smb2_opendir(nasCtx, path.c_str());
  if (!dir) {
    nasLastError = "SMB opendir failed: " + path + ": " + smb2_get_error(nasCtx);
    nasLastError.trim();
    const bool comm = smbIsCommFailure();
    Serial.printf("%s (nterror 0x%08x, %s)\n", nasLastError.c_str(), (unsigned)smb2_get_nterror(nasCtx),
                  comm ? "communication failure" : "folder skipped");
    return comm ? SCAN_COMM_FAILED : SCAN_SKIPPED;
  }
  std::vector<String> subDirs;
  struct smb2dirent* ent;
  while ((ent = smb2_readdir(nasCtx, dir)) != nullptr) {
    if (isSkipped(ent->name)) continue;
    String full = path.length() ? path + "/" + ent->name : String(ent->name);
    if (ent->st.smb2_type == SMB2_TYPE_DIRECTORY) {
      if (depth < NAS_MAX_DEPTH) subDirs.push_back(full);
    } else if (ent->st.smb2_type == SMB2_TYPE_FILE && isAudioFile(ent->name) && (int)out.size() < NAS_MAX_TRACKS) {
      out.push_back({ full, (uint32_t)ent->st.smb2_mtime, (uint32_t)ent->st.smb2_size });
    }
  }
  smb2_closedir(nasCtx, dir);
  for (const String& sub : subDirs) {
    if ((int)out.size() >= NAS_MAX_TRACKS) break;
    // 読めないサブフォルダ（権限なし等）は飛ばして続ける。通信が途切れたときは、
    // 一部しか列挙できていないので、全体を失敗にする（途中までの一覧を成功として保存しない）
    if (scanDir(sub, depth + 1, out) == SCAN_COMM_FAILED) return SCAN_COMM_FAILED;
  }
  return SCAN_OK;
}

// フォルダー部分を比べ、同じならファイル名を比べる（大文字小文字を区別しない）
static bool comparePaths(const String& a, const String& b) {
  int slashA = a.lastIndexOf('/'), slashB = b.lastIndexOf('/');
  String dirA = slashA < 0 ? String() : a.substring(0, slashA);
  String dirB = slashB < 0 ? String() : b.substring(0, slashB);
  int c = strcasecmp(dirA.c_str(), dirB.c_str());
  if (c == 0) c = strcmp(dirA.c_str(), dirB.c_str());  // 大文字小文字だけが違うフォルダーを混ぜない
  if (c == 0) c = strcasecmp(a.c_str() + slashA + 1, b.c_str() + slashB + 1);
  return c < 0;
}

#include "NasDlna.h"

// 設定フォルダ以下のMP3を名前順で列挙する（DLNAはサーバーの並び順）
static bool nasScan(std::vector<NasTrack>& out) {
  if (nasConfig.dlna) {
    if (!dlnaScan(out)) {
      nasFailCount = nasFailCount + 1;
      return false;
    }
    nasFailCount = 0;
    return true;
  }
  nasDisconnect();  // 長時間使っていない接続は切れていることがあるので、つなぎ直す
  if (!nasConnect()) return false;
  nasLastError = "";
  if (scanDir(nasConfig.folder, 0, out) != SCAN_OK) {  // 設定フォルダー自体が読めない場合も、途中で通信が途切れた場合も失敗
    nasFailCount = nasFailCount + 1;  // 接続はできてもフォルダが読めない場合も数える
    nasDisconnect();
    return false;
  }
  nasFailCount = 0;
  // フォルダーごとにまとまるよう、フォルダー、ファイル名の順で並べる
  std::sort(out.begin(), out.end(), [](const NasTrack& a, const NasTrack& b) { return comparePaths(a.path, b.path); });
  Serial.printf("NAS scan: %u audio files\n", (unsigned)out.size());
  return true;
}

// ========== ファイルの読み出し ==========
// 再生が途切れないよう、非同期読み出しを1つずつ先行して出しておく
static const size_t SMB_CHUNK_SIZE = 16 * 1024;
static uint8_t smbChunk[SMB_CHUNK_SIZE];

class SmbSource : public AudioSource {
public:
  ~SmbSource() override { close(); }

  bool open(const String& path) {
    if (!nasConnect()) return false;
    fh = smb2_open(nasCtx, path.c_str(), O_RDONLY);
    struct smb2_stat_64 st;
    if (!fh || smb2_fstat(nasCtx, fh, &st) != 0) {
      nasLastError = "SMB open failed: " + path + ": " + smb2_get_error(nasCtx);
      Serial.println(nasLastError);
      fail();
      return false;
    }
    size = st.smb2_size;
    uint32_t maxRead = smb2_get_max_read_size(nasCtx);
    chunkMax = maxRead < SMB_CHUNK_SIZE ? maxRead : SMB_CHUNK_SIZE;
    nasLastError = "";
    nasFailCount = 0;
    return true;
  }

  uint32_t fileSize() const { return (uint32_t)size; }
  uint32_t length() const override { return size <= UINT32_MAX ? (uint32_t)size : 0; }
  bool seekable() const override { return true; }

  bool seek(uint32_t pos) override {
    if (!fh || failed) return false;
    // 応答待ちの読み出しは、受け取ってから捨てる
    unsigned long t0 = millis();
    while (pending && !failed && millis() - t0 < NAS_TIMEOUT_S * 1000UL) {
      service();
      delay(2);
    }
    if (pending) failed = true;
    if (failed) return false;
    offset = min((uint64_t)pos, size);
    chunkLen = chunkPos = 0;
    return true;
  }

  int read(uint8_t* dst, size_t max) override {
    service();
    if (!failed && !pending && chunkPos == chunkLen && offset < size) {
      uint32_t want = (uint32_t)min((uint64_t)chunkMax, size - offset);
      chunkPos = chunkLen = 0;
      pending = true;
      if (smb2_pread_async(nasCtx, fh, smbChunk, want, offset, onRead, this) != 0) {
        pending = false;
        failed = true;
      }
      service();
    }
    if (chunkPos < chunkLen) {
      size_t n = min(max, chunkLen - chunkPos);
      memcpy(dst, smbChunk + chunkPos, n);
      chunkPos += n;
      return (int)n;
    }
    return failed ? -1 : 0;
  }

  bool ended() override { return !pending && chunkPos == chunkLen && offset >= size; }

  void idle() override { service(); }

private:
  struct smb2fh* fh = nullptr;
  uint64_t size = 0, offset = 0;
  size_t chunkMax = 0, chunkLen = 0, chunkPos = 0;
  bool pending = false, failed = false;

  static void onRead(struct smb2_context*, int status, void*, void* self) {
    SmbSource* s = (SmbSource*)self;
    s->pending = false;
    if (status < 0) s->failed = true;
    else if (status == 0) s->size = s->offset;  // 途中でファイルが短くなった
    else {
      s->chunkLen = status;
      s->offset += status;
    }
  }

  // 受信・送信できる分を処理する（待たない）
  void service() {
    if (!nasCtx || failed) return;
    for (int i = 0; i < 32; i++) {
      struct pollfd pfd = {};
      pfd.fd = smb2_get_fd(nasCtx);
      pfd.events = smb2_which_events(nasCtx);
      if (poll(&pfd, 1, 0) <= 0 || pfd.revents == 0) break;
      if (smb2_service(nasCtx, pfd.revents) < 0) {
        nasLastError = String("SMB read failed: ") + smb2_get_error(nasCtx);
        Serial.println(nasLastError);
        failed = true;
        break;
      }
    }
  }

  void fail() {
    nasDisconnect();
    fh = nullptr;
    pending = false;
  }

  void close() {
    if (!nasCtx || !fh) return;
    // 応答待ちの読み出しがあれば受け取ってから閉じる
    unsigned long t0 = millis();
    while (pending && !failed && millis() - t0 < NAS_TIMEOUT_S * 1000UL) {
      service();
      delay(2);
    }
    if (pending || failed || smb2_close(nasCtx, fh) != 0) fail();
    fh = nullptr;
  }
};

#endif  // NAS_SMB_H
