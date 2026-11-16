#ifndef SSH_SERVER_H
#define SSH_SERVER_H

// 最小構成のSSH-2サーバー（SFTPサブシステム専用）。mbedTLSで実装。
//   鍵交換 : ecdh-sha2-nistp256
//   ホスト鍵: ecdsa-sha2-nistp256（初回起動時に生成しNVSに保存）
//   暗号   : aes128-ctr
//   MAC    : hmac-sha2-256
//   認証   : password
//   チャネル: session 1本（subsystem "sftp" のみ）

#include <WiFi.h>
#include <Preferences.h>
#include "mbedtls/aes.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/base64.h"
#include "mbedtls/bignum.h"
#include "mbedtls/error.h"
#if __has_include("psa/crypto.h")
#include "psa/crypto.h"
#endif

// ========== バイト列の読み書き ==========
struct Wr {
  uint8_t* p;
  size_t cap;
  size_t n = 0;
  bool err = false;
  // バッファへ書き込む
  Wr(uint8_t* buf, size_t capacity) : p(buf), cap(capacity) {}
  // 生バイト列を追記（容量超過ならerr）
  void bytes(const void* d, size_t len) {
    if (n + len > cap) { err = true; return; }
    memcpy(p + n, d, len);
    n += len;
  }
  void u8(uint8_t v) { bytes(&v, 1); }
  // 32bit整数をbig-endianで追記
  void u32(uint32_t v) {
    uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    bytes(b, 4);
  }
  void u64(uint64_t v) { u32((uint32_t)(v >> 32)); u32((uint32_t)v); }
  void str(const void* d, size_t len) { u32((uint32_t)len); bytes(d, len); }
  void str(const char* s) { str(s, strlen(s)); }
  // 符号なし big-endian 整数を SSH の mpint として書く
  void mpint(const uint8_t* be, size_t len) {
    while (len > 0 && be[0] == 0) { be++; len--; }
    if (len == 0) { u32(0); return; }
    bool pad = (be[0] & 0x80) != 0;
    u32((uint32_t)(len + (pad ? 1 : 0)));
    if (pad) u8(0);
    bytes(be, len);
  }
  // 書き込み済み位置の32bit値を書き換え（長さ確定用）
  void patchU32(size_t at, uint32_t v) {
    p[at] = v >> 24; p[at + 1] = v >> 16; p[at + 2] = v >> 8; p[at + 3] = v;
  }
};

struct Rd {
  const uint8_t* p;
  size_t n;
  size_t pos = 0;
  bool err = false;
  // バッファから読み出す
  Rd(const uint8_t* buf, size_t len) : p(buf), n(len) {}
  size_t left() const { return n - pos; }
  // 1バイト読み出し
  uint8_t u8() {
    if (pos + 1 > n) { err = true; return 0; }
    return p[pos++];
  }
  // 32bit整数をbig-endianで読み出し
  uint32_t u32() {
    if (pos + 4 > n) { err = true; pos = n; return 0; }
    uint32_t v = ((uint32_t)p[pos] << 24) | ((uint32_t)p[pos + 1] << 16) | ((uint32_t)p[pos + 2] << 8) | p[pos + 3];
    pos += 4;
    return v;
  }
  // 64bit整数を読み出し
  uint64_t u64() {
    uint64_t hi = u32();
    uint64_t lo = u32();
    return (hi << 32) | lo;
  }
  // 長さ付きデータを読み出し（ポインタと長さを返す）
  const uint8_t* str(size_t& len) {
    uint32_t l = u32();
    if (err || pos + l > n) { err = true; len = 0; return nullptr; }
    const uint8_t* r = p + pos;
    pos += l;
    len = l;
    return r;
  }
  // 長さ付きデータをStringとして読み出し
  String strS() {
    size_t l;
    const uint8_t* s = str(l);
    String out;
    if (s) {
      out.reserve(l);
      for (size_t i = 0; i < l; i++) out += (char)s[i];
    }
    return out;
  }
};

// ========== SSHメッセージ番号 ==========
enum {
  SSH_MSG_DISCONNECT = 1, SSH_MSG_IGNORE = 2, SSH_MSG_UNIMPLEMENTED = 3, SSH_MSG_DEBUG = 4,
  SSH_MSG_SERVICE_REQUEST = 5, SSH_MSG_SERVICE_ACCEPT = 6,
  SSH_MSG_KEXINIT = 20, SSH_MSG_NEWKEYS = 21,
  SSH_MSG_KEX_ECDH_INIT = 30, SSH_MSG_KEX_ECDH_REPLY = 31,
  SSH_MSG_USERAUTH_REQUEST = 50, SSH_MSG_USERAUTH_FAILURE = 51, SSH_MSG_USERAUTH_SUCCESS = 52,
  SSH_MSG_GLOBAL_REQUEST = 80, SSH_MSG_REQUEST_FAILURE = 82,
  SSH_MSG_CHANNEL_OPEN = 90, SSH_MSG_CHANNEL_OPEN_CONFIRMATION = 91, SSH_MSG_CHANNEL_OPEN_FAILURE = 92,
  SSH_MSG_CHANNEL_WINDOW_ADJUST = 93, SSH_MSG_CHANNEL_DATA = 94, SSH_MSG_CHANNEL_EXTENDED_DATA = 95,
  SSH_MSG_CHANNEL_EOF = 96, SSH_MSG_CHANNEL_CLOSE = 97, SSH_MSG_CHANNEL_REQUEST = 98,
  SSH_MSG_CHANNEL_SUCCESS = 99, SSH_MSG_CHANNEL_FAILURE = 100
};

// 認証情報（既定はconfig.h、ipconfig.txt があればその値で上書きされる）
static String sftpUser = SFTP_USER;
static String sftpPassword = SFTP_PASSWORD;

static const char* SSH_VERSION_STRING = "SSH-2.0-ESP32SFTP_1.0";
static const char* SSH_KEX_NAME = "ecdh-sha2-nistp256";
static const char* SSH_HOSTKEY_NAME = "ecdsa-sha2-nistp256";
static const char* SSH_CIPHER_NAME = "aes128-ctr";
static const char* SSH_MAC_NAME = "hmac-sha2-256";

static const size_t SSH_MAX_PACKET = 35000;  // 受信を許可するSSHパケット長の上限
static const size_t SSH_RX_CAP = SSH_MAX_PACKET + 64;
static const size_t SSH_TX_CAP = 33600;
static const size_t SSH_CHAN_MAX_DATA = 32000;  // 1回のCHANNEL_DATAで送るデータ長の上限
static const size_t SSH_KEXINIT_CAP = 4096;

// ========== 共通の暗号コンテキスト・ホスト鍵 ==========
static mbedtls_entropy_context sshEntropy;
static mbedtls_ctr_drbg_context sshDrbg;
static mbedtls_ecp_group sshGrp;
static mbedtls_mpi sshHostD;
static mbedtls_ecp_point sshHostQ;
static uint8_t sshHostBlob[160];
static size_t sshHostBlobLen = 0;

// mbedTLSのエラーをシリアルに出力
static void sshLogError(const char* what, int ret) {
  char buf[100];
  mbedtls_strerror(ret, buf, sizeof(buf));
  Serial.printf("SSH: %s failed: -0x%04X %s\n", what, (unsigned)-ret, buf);
}

// PSRAMがあればそこから、無ければ通常ヒープから確保
static void* sshAlloc(size_t n) {
  void* p = nullptr;
  if (psramFound()) p = ps_malloc(n);
  if (!p) p = malloc(n);
  return p;
}

// 初期化。成功時、ホスト鍵のフィンガープリント（OpenSSH形式 SHA256:...）を返す。
static bool sshInit(String& fingerprint) {
#if __has_include("psa/crypto.h")
  psa_crypto_init();
#endif
  int ret;
  mbedtls_entropy_init(&sshEntropy);
  mbedtls_ctr_drbg_init(&sshDrbg);
  mbedtls_ecp_group_init(&sshGrp);
  mbedtls_mpi_init(&sshHostD);
  mbedtls_ecp_point_init(&sshHostQ);

  const char* pers = "esp32_sftp";
  if ((ret = mbedtls_ctr_drbg_seed(&sshDrbg, mbedtls_entropy_func, &sshEntropy,
                                   (const unsigned char*)pers, strlen(pers))) != 0) {
    sshLogError("drbg_seed", ret);
    return false;
  }
  if ((ret = mbedtls_ecp_group_load(&sshGrp, MBEDTLS_ECP_DP_SECP256R1)) != 0) {
    sshLogError("group_load", ret);
    return false;
  }

  mbedtls_ecp_keypair kp;
  mbedtls_ecp_keypair_init(&kp);
  bool ok = false;
  Preferences prefs;
  do {
    if (!prefs.begin("sftp", false)) {
      Serial.println("SSH: NVS open failed");
      break;
    }
    uint8_t dBytes[32];
    bool loaded = false;
    if (prefs.getBytesLength("hostkey") == sizeof(dBytes)) {
      prefs.getBytes("hostkey", dBytes, sizeof(dBytes));
      if (mbedtls_ecp_read_key(MBEDTLS_ECP_DP_SECP256R1, &kp, dBytes, sizeof(dBytes)) == 0 &&
          mbedtls_ecp_keypair_calc_public(&kp, mbedtls_ctr_drbg_random, &sshDrbg) == 0) {
        loaded = true;
      }
    }
    if (!loaded) {
      Serial.println("SSH: generating host key (first boot)...");
      mbedtls_ecp_keypair_free(&kp);
      mbedtls_ecp_keypair_init(&kp);
      if ((ret = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, &kp, mbedtls_ctr_drbg_random, &sshDrbg)) != 0) {
        sshLogError("ecp_gen_key", ret);
        break;
      }
      mbedtls_mpi d;
      mbedtls_mpi_init(&d);
      ret = mbedtls_ecp_export(&kp, nullptr, &d, nullptr);
      if (ret == 0) ret = mbedtls_mpi_write_binary(&d, dBytes, sizeof(dBytes));
      mbedtls_mpi_free(&d);
      if (ret != 0) { sshLogError("export_key", ret); break; }
      prefs.putBytes("hostkey", dBytes, sizeof(dBytes));
    }
    if ((ret = mbedtls_ecp_export(&kp, &sshGrp, &sshHostD, &sshHostQ)) != 0) {
      sshLogError("ecp_export", ret);
      break;
    }
    ok = true;
  } while (false);
  prefs.end();
  mbedtls_ecp_keypair_free(&kp);
  if (!ok) return false;

  uint8_t q[65];
  size_t qlen = 0;
  if ((ret = mbedtls_ecp_point_write_binary(&sshGrp, &sshHostQ, MBEDTLS_ECP_PF_UNCOMPRESSED, &qlen, q, sizeof(q))) != 0) {
    sshLogError("point_write", ret);
    return false;
  }
  Wr w(sshHostBlob, sizeof(sshHostBlob));
  w.str(SSH_HOSTKEY_NAME);
  w.str("nistp256");
  w.str(q, qlen);
  if (w.err) return false;
  sshHostBlobLen = w.n;

  uint8_t hash[32];
  mbedtls_sha256(sshHostBlob, sshHostBlobLen, hash, 0);
  char b64[64];
  size_t olen = 0;
  mbedtls_base64_encode((unsigned char*)b64, sizeof(b64) - 1, &olen, hash, sizeof(hash));
  b64[olen] = 0;
  while (olen > 0 && b64[olen - 1] == '=') b64[--olen] = 0;
  fingerprint = String("SHA256:") + b64;
  return true;
}

// ========== SSHセッション（接続1本分） ==========
class SshSession {
 public:
  bool active() const { return active_; }
  bool authenticated() const { return authed_; }
  bool channelOpen() const { return chOpen_ && sftpStarted_; }

  // SFTP層が参照する、チャネルで受信済みのデータ
  uint8_t* chBuf = nullptr;
  size_t chLen = 0;

  // 送受信・チャネル用バッファと暗号コンテキストを確保
  bool allocBuffers() {
    rx_ = (uint8_t*)sshAlloc(SSH_RX_CAP);
    tx_ = (uint8_t*)sshAlloc(SSH_TX_CAP);
    pl_ = (uint8_t*)sshAlloc(SSH_TX_CAP);
    kexC_ = (uint8_t*)sshAlloc(SSH_KEXINIT_CAP);
    chCap_ = 131072;
    chBuf = (uint8_t*)sshAlloc(chCap_);
    if (!chBuf) {
      chCap_ = 65536;
      chBuf = (uint8_t*)sshAlloc(chCap_);
    }
    if (!rx_ || !tx_ || !pl_ || !kexC_ || !chBuf) return false;
    mbedtls_aes_init(&aesIn_);
    mbedtls_aes_init(&aesOut_);
    mbedtls_md_init(&md_);
    if (mbedtls_md_setup(&md_, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1) != 0) return false;
    return true;
  }

  // 新しい接続でセッションを開始（バージョン文字列とKEXINITを送信）
  void begin(WiFiClient client) {
    end();
    cli_ = client;
    cli_.setNoDelay(true);
    active_ = true;
    state_ = ST_VERSION;
    startMs_ = millis();
    rxLen_ = 0;
    rxHdr_ = false;
    seqIn_ = seqOut_ = 0;
    encIn_ = encOut_ = false;
    authed_ = false;
    authFails_ = 0;
    chOpen_ = sftpStarted_ = false;
    chLen = 0;
    pendingAdjust_ = 0;
    ourWindow_ = (uint32_t)chCap_;
    haveSession_ = false;
    discardNext_ = false;
    ourKexSent_ = false;
    versionLine_ = "";
    // こちらのバージョン文字列を送って、直後にKEXINITも送る
    String v = String(SSH_VERSION_STRING) + "\r\n";
    writeAll((const uint8_t*)v.c_str(), v.length());
    sendKexInit();
  }

  // 接続を閉じる
  void end() {
    if (cli_) cli_.stop();
    active_ = false;
  }

  // 受信処理。接続が終了したら false。
  bool poll() {
    if (!active_) return false;
    if (state_ == ST_VERSION && !readVersion()) return !closing();
    if (!active_) return false;
    for (int i = 0; i < 8 && active_ && state_ != ST_VERSION; i++) {
      int r = readPacket();
      if (r < 0) { fail(); break; }
      if (r == 0) break;
    }
    if (active_ && !authed_ && millis() - startMs_ > SSH_AUTH_TIMEOUT_MS) {
      Serial.println("SSH: authentication timed out");
      disconnect(2, "Authentication timeout");
    }
    if (active_ && !cli_.connected() && cli_.available() == 0) {
      end();
    }
    return active_;
  }

  // チャネルへ送信（SFTP層から呼ぶ）。ウィンドウが空くまで受信処理を回して待つ。
  bool sendChannelData(const uint8_t* d, size_t len) {
    unsigned long lastProgress = millis();
    while (len > 0) {
      if (!active_ || !chOpen_) return false;
      size_t chunk = len;
      if (chunk > peerMaxPkt_) chunk = peerMaxPkt_;
      if (chunk > peerWindow_) chunk = peerWindow_;
      if (chunk > SSH_CHAN_MAX_DATA) chunk = SSH_CHAN_MAX_DATA;
      if (chunk == 0) {
        if (millis() - lastProgress > SSH_IO_TIMEOUT_MS) {
          Serial.println("SSH: window wait timed out");
          fail();
          return false;
        }
        int r = readPacket();
        if (r < 0) { fail(); return false; }
        if (r == 0) delay(1);
        continue;
      }
      Wr w(pl_, SSH_TX_CAP);
      w.u8(SSH_MSG_CHANNEL_DATA);
      w.u32(chPeer_);
      w.str(d, chunk);
      if (!sendPacket(pl_, w.n)) return false;
      peerWindow_ -= chunk;
      d += chunk;
      len -= chunk;
      lastProgress = millis();
    }
    return true;
  }

  // SFTP層が chBuf の先頭 n バイトを処理し終えたとき呼ぶ
  void consume(size_t n) {
    if (n > chLen) n = chLen;
    memmove(chBuf, chBuf + n, chLen - n);
    chLen -= n;
    pendingAdjust_ += n;
    if (chOpen_ && pendingAdjust_ >= chCap_ / 4) flushAdjust();
  }

  size_t chCapacity() const { return chCap_; }

  // 異常終了として接続を閉じる
  void fail() {
    end();
  }

  // DISCONNECTを送って切断
  void disconnect(uint32_t reason, const char* msg) {
    if (!active_) return;
    Wr w(pl_, SSH_TX_CAP);
    w.u8(SSH_MSG_DISCONNECT);
    w.u32(reason);
    w.str(msg);
    w.str("");
    sendPacket(pl_, w.n);
    end();
  }

 private:
  enum State { ST_VERSION, ST_KEXINIT, ST_KEXECDH, ST_NEWKEYS, ST_RUNNING };

  bool closing() const { return !active_; }

  // ---------- 低レベル送受信 ----------
  // 全バイト送信（無通信タイムアウトあり）
  bool writeAll(const uint8_t* d, size_t len) {
    size_t off = 0;
    unsigned long lastProgress = millis();
    while (off < len) {
      if (!cli_.connected()) return false;
      size_t n = cli_.write(d + off, len - off);
      if (n > 0) {
        off += n;
        lastProgress = millis();
      } else if (millis() - lastProgress > SSH_IO_TIMEOUT_MS) {
        return false;
      } else {
        delay(1);
      }
    }
    return true;
  }

  // HMAC-SHA256（シーケンス番号＋データ）を計算
  void macCompute(const uint8_t* key, uint32_t seq, const uint8_t* d, size_t len, uint8_t* out) {
    uint8_t s[4] = {(uint8_t)(seq >> 24), (uint8_t)(seq >> 16), (uint8_t)(seq >> 8), (uint8_t)seq};
    mbedtls_md_hmac_starts(&md_, key, 32);
    mbedtls_md_hmac_update(&md_, s, 4);
    mbedtls_md_hmac_update(&md_, d, len);
    mbedtls_md_hmac_finish(&md_, out);
  }

  // SSHパケットを組み立てて送信（暗号化・MAC付与）
  bool sendPacket(const uint8_t* payload, size_t len) {
    if (!active_) return false;
    size_t blk = encOut_ ? 16 : 8;
    size_t pad = blk - ((5 + len) % blk);
    if (pad < 4) pad += blk;
    size_t total = 5 + len + pad;
    if (total + 32 > SSH_TX_CAP + 64) return false;
    uint8_t* t = tx_;
    uint32_t pl = (uint32_t)(1 + len + pad);
    t[0] = pl >> 24; t[1] = pl >> 16; t[2] = pl >> 8; t[3] = pl;
    t[4] = (uint8_t)pad;
    memcpy(t + 5, payload, len);
    mbedtls_ctr_drbg_random(&sshDrbg, t + 5 + len, pad);
    if (encOut_) {
      macCompute(macKeyOut_, seqOut_, t, total, t + total);
      mbedtls_aes_crypt_ctr(&aesOut_, total, &offOut_, ncOut_, sbOut_, t, t);
      total += 32;
    }
    seqOut_++;
    if (!writeAll(t, total)) {
      end();
      return false;
    }
    return true;
  }

  bool sendSimple(uint8_t type) { return sendPacket(&type, 1); }

  // バージョン文字列の受信。完了したらtrue
  bool readVersion() {
    while (cli_.available() > 0) {
      int c = cli_.read();
      if (c < 0) break;
      if (c == '\n') {
        String line = versionLine_;
        versionLine_ = "";
        line.trim();
        if (line.startsWith("SSH-")) {
          vc_ = line;
          vs_ = SSH_VERSION_STRING;
          if (!line.startsWith("SSH-2.0-") && !line.startsWith("SSH-1.99-")) {
            Serial.println("SSH: unsupported protocol version");
            end();
            return false;
          }
          state_ = ST_KEXINIT;
          return true;
        }
      } else if (versionLine_.length() < 255) {
        versionLine_ += (char)c;
      }
    }
    if (millis() - startMs_ > SSH_AUTH_TIMEOUT_MS) end();
    if (!cli_.connected() && cli_.available() == 0) end();
    return false;
  }

  // 戻り値: 1=パケット処理した / 0=データ不足 / -1=エラー
  // SSHパケットを1つ受信・復号・検証して処理（1=処理済/0=不足/-1=エラー）
  int readPacket() {
    if (!active_) return -1;
    int avail = cli_.available();
    if (avail > 0) {
      size_t room = SSH_RX_CAP - rxLen_;
      size_t want = (size_t)avail < room ? (size_t)avail : room;
      if (want > 0) {
        int n = cli_.read(rx_ + rxLen_, want);
        if (n > 0) rxLen_ += n;
      }
    }

    size_t blk = encIn_ ? 16 : 8;
    if (!rxHdr_) {
      if (rxLen_ < blk) return 0;
      if (encIn_) mbedtls_aes_crypt_ctr(&aesIn_, 16, &offIn_, ncIn_, sbIn_, rx_, rx_);
      rxPktLen_ = ((uint32_t)rx_[0] << 24) | ((uint32_t)rx_[1] << 16) | ((uint32_t)rx_[2] << 8) | rx_[3];
      if (rxPktLen_ < 12 || rxPktLen_ > SSH_MAX_PACKET || ((rxPktLen_ + 4) % blk) != 0) {
        Serial.printf("SSH: bad packet length %u\n", (unsigned)rxPktLen_);
        return -1;
      }
      rxHdr_ = true;
    }
    size_t macLen = encIn_ ? 32 : 0;
    size_t total = 4 + (size_t)rxPktLen_;
    if (rxLen_ < total + macLen) return 0;

    if (encIn_) {
      if (total > 16) mbedtls_aes_crypt_ctr(&aesIn_, total - 16, &offIn_, ncIn_, sbIn_, rx_ + 16, rx_ + 16);
      uint8_t mac[32];
      macCompute(macKeyIn_, seqIn_, rx_, total, mac);
      uint8_t diff = 0;
      for (int i = 0; i < 32; i++) diff |= mac[i] ^ rx_[total + i];
      if (diff != 0) {
        Serial.println("SSH: MAC verification failed");
        return -1;
      }
    }
    seqIn_++;

    uint8_t padLen = rx_[4];
    int r = 1;
    if (padLen < 4 || (size_t)padLen + 1 > rxPktLen_) {
      r = -1;
    } else {
      size_t payloadLen = rxPktLen_ - padLen - 1;
      if (payloadLen == 0) {
        r = -1;
      } else if (discardNext_) {
        discardNext_ = false;
      } else if (!handlePacket(rx_ + 5, payloadLen)) {
        r = active_ ? -1 : 1;
      }
    }
    // 消費（NEWKEYSで鍵が切り替わっても、後続データは未復号のまま残っている）
    size_t used = total + macLen;
    if (used > rxLen_) used = rxLen_;
    memmove(rx_, rx_ + used, rxLen_ - used);
    rxLen_ -= used;
    rxHdr_ = false;
    return r;
  }

  // ---------- 鍵交換 ----------
  // カンマ区切りのリストに名前が含まれるか
  static bool listHas(const uint8_t* s, size_t len, const char* name) {
    size_t nl = strlen(name);
    size_t i = 0;
    while (i <= len) {
      size_t j = i;
      while (j < len && s[j] != ',') j++;
      if (j - i == nl && memcmp(s + i, name, nl) == 0) return true;
      i = j + 1;
    }
    return false;
  }

  // リスト先頭が指定の名前か
  static bool listFirstIs(const uint8_t* s, size_t len, const char* name) {
    size_t nl = strlen(name);
    size_t j = 0;
    while (j < len && s[j] != ',') j++;
    return j == nl && memcmp(s, name, nl) == 0;
  }

  // こちらのKEXINIT（対応アルゴリズム一覧）を送信
  void sendKexInit() {
    Wr w(kexS_, sizeof(kexS_));
    w.u8(SSH_MSG_KEXINIT);
    uint8_t cookie[16];
    mbedtls_ctr_drbg_random(&sshDrbg, cookie, sizeof(cookie));
    w.bytes(cookie, sizeof(cookie));
    w.str(SSH_KEX_NAME);
    w.str(SSH_HOSTKEY_NAME);
    w.str(SSH_CIPHER_NAME);
    w.str(SSH_CIPHER_NAME);
    w.str(SSH_MAC_NAME);
    w.str(SSH_MAC_NAME);
    w.str("none");
    w.str("none");
    w.str("");
    w.str("");
    w.u8(0);
    w.u32(0);
    kexSLen_ = w.n;
    ourKexSent_ = true;
    sendPacket(kexS_, kexSLen_);
  }

  // クライアントのKEXINITを検証
  bool handleKexInit(const uint8_t* d, size_t len) {
    if (len > SSH_KEXINIT_CAP) return false;
    memcpy(kexC_, d, len);
    kexCLen_ = len;

    Rd r(d, len);
    r.u8();
    r.pos += 16;
    const uint8_t* lists[10];
    size_t lens[10];
    for (int i = 0; i < 10; i++) lists[i] = r.str(lens[i]);
    bool first = r.u8() != 0;
    if (r.err) return false;

    bool ok = listHas(lists[0], lens[0], SSH_KEX_NAME) && listHas(lists[1], lens[1], SSH_HOSTKEY_NAME) &&
              listHas(lists[2], lens[2], SSH_CIPHER_NAME) && listHas(lists[3], lens[3], SSH_CIPHER_NAME) &&
              listHas(lists[4], lens[4], SSH_MAC_NAME) && listHas(lists[5], lens[5], SSH_MAC_NAME) &&
              listHas(lists[6], lens[6], "none") && listHas(lists[7], lens[7], "none");
    if (!ok) {
      Serial.println("SSH: no common algorithms (need ecdh-sha2-nistp256 / ecdsa-sha2-nistp256 / aes128-ctr / hmac-sha2-256)");
      disconnect(3, "No matching algorithms");
      return false;
    }
    if (first && (!listFirstIs(lists[0], lens[0], SSH_KEX_NAME) || !listFirstIs(lists[1], lens[1], SSH_HOSTKEY_NAME))) {
      discardNext_ = true;  // 推測が外れた鍵交換パケットは捨てる
    }
    if (!ourKexSent_) sendKexInit();  // 再鍵交換（クライアント起点）
    state_ = ST_KEXECDH;
    return true;
  }

  // 長さ付きデータをハッシュに追加
  static void hashStr(mbedtls_sha256_context* c, const uint8_t* d, size_t len) {
    uint8_t l[4] = {(uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len};
    mbedtls_sha256_update(c, l, 4);
    mbedtls_sha256_update(c, d, len);
  }

  // ECDH鍵交換：共有鍵・交換ハッシュ・署名を計算して応答、鍵を導出
  bool handleEcdhInit(const uint8_t* d, size_t len) {
    Rd r(d, len);
    r.u8();
    size_t qcLen;
    const uint8_t* qc = r.str(qcLen);
    if (r.err || qcLen != 65 || qc[0] != 0x04) return false;

    int ret;
    mbedtls_ecp_point Qc, Qs;
    mbedtls_mpi dS, z, sr, ss;
    mbedtls_ecp_point_init(&Qc);
    mbedtls_ecp_point_init(&Qs);
    mbedtls_mpi_init(&dS);
    mbedtls_mpi_init(&z);
    mbedtls_mpi_init(&sr);
    mbedtls_mpi_init(&ss);

    uint8_t qs[65], kBytes[32], H[32], digest[32], rb[32], sb[32];
    size_t qsLen = 0;
    bool ok = false;
    do {
      if ((ret = mbedtls_ecp_point_read_binary(&sshGrp, &Qc, qc, qcLen)) != 0) { sshLogError("read_point", ret); break; }
      if ((ret = mbedtls_ecp_check_pubkey(&sshGrp, &Qc)) != 0) { sshLogError("check_pubkey", ret); break; }
      if ((ret = mbedtls_ecdh_gen_public(&sshGrp, &dS, &Qs, mbedtls_ctr_drbg_random, &sshDrbg)) != 0) { sshLogError("ecdh_gen_public", ret); break; }
      if ((ret = mbedtls_ecdh_compute_shared(&sshGrp, &z, &Qc, &dS, mbedtls_ctr_drbg_random, &sshDrbg)) != 0) { sshLogError("ecdh_compute_shared", ret); break; }
      if ((ret = mbedtls_ecp_point_write_binary(&sshGrp, &Qs, MBEDTLS_ECP_PF_UNCOMPRESSED, &qsLen, qs, sizeof(qs))) != 0) { sshLogError("write_point", ret); break; }
      if ((ret = mbedtls_mpi_write_binary(&z, kBytes, sizeof(kBytes))) != 0) { sshLogError("write_K", ret); break; }

      // K の mpint 表現
      Wr kw(kMpint_, sizeof(kMpint_));
      kw.mpint(kBytes, sizeof(kBytes));
      kMpintLen_ = kw.n;

      // 交換ハッシュ H
      mbedtls_sha256_context sc;
      mbedtls_sha256_init(&sc);
      mbedtls_sha256_starts(&sc, 0);
      hashStr(&sc, (const uint8_t*)vc_.c_str(), vc_.length());
      hashStr(&sc, (const uint8_t*)vs_.c_str(), vs_.length());
      hashStr(&sc, kexC_, kexCLen_);
      hashStr(&sc, kexS_, kexSLen_);
      hashStr(&sc, sshHostBlob, sshHostBlobLen);
      hashStr(&sc, qc, qcLen);
      hashStr(&sc, qs, qsLen);
      mbedtls_sha256_update(&sc, kMpint_, kMpintLen_);
      mbedtls_sha256_finish(&sc, H);
      mbedtls_sha256_free(&sc);

      if (!haveSession_) {
        memcpy(sessionId_, H, 32);
        haveSession_ = true;
      }

      // 署名（ECDSA/SHA-256 で H に署名）
      mbedtls_sha256(H, 32, digest, 0);
      if ((ret = mbedtls_ecdsa_sign(&sshGrp, &sr, &ss, &sshHostD, digest, 32, mbedtls_ctr_drbg_random, &sshDrbg)) != 0) { sshLogError("ecdsa_sign", ret); break; }
      mbedtls_mpi_write_binary(&sr, rb, 32);
      mbedtls_mpi_write_binary(&ss, sb, 32);
      ok = true;
    } while (false);

    mbedtls_ecp_point_free(&Qc);
    mbedtls_ecp_point_free(&Qs);
    mbedtls_mpi_free(&dS);
    mbedtls_mpi_free(&z);
    mbedtls_mpi_free(&sr);
    mbedtls_mpi_free(&ss);
    if (!ok) return false;

    uint8_t sigInner[80], sigBlob[128];
    Wr si(sigInner, sizeof(sigInner));
    si.mpint(rb, 32);
    si.mpint(sb, 32);
    Wr sg(sigBlob, sizeof(sigBlob));
    sg.str(SSH_HOSTKEY_NAME);
    sg.str(sigInner, si.n);

    Wr w(pl_, SSH_TX_CAP);
    w.u8(SSH_MSG_KEX_ECDH_REPLY);
    w.str(sshHostBlob, sshHostBlobLen);
    w.str(qs, qsLen);
    w.str(sigBlob, sg.n);
    if (w.err || si.err || sg.err) return false;
    if (!sendPacket(pl_, w.n)) return false;

    // 鍵導出（RFC 4253 7.2）。送信側はNEWKEYS送信直後に切り替える
    uint8_t ivIn[32], ivOut[32], keyIn[32], keyOut[32], macIn[32], macOut[32];
    derive('A', H, ivIn);
    derive('B', H, ivOut);
    derive('C', H, keyIn);
    derive('D', H, keyOut);
    derive('E', H, macIn);
    derive('F', H, macOut);
    memcpy(pIvIn_, ivIn, 16);
    memcpy(pKeyIn_, keyIn, 16);
    memcpy(pMacIn_, macIn, 32);

    if (!sendSimple(SSH_MSG_NEWKEYS)) return false;
    mbedtls_aes_setkey_enc(&aesOut_, keyOut, 128);
    memcpy(ncOut_, ivOut, 16);
    offOut_ = 0;
    memcpy(macKeyOut_, macOut, 32);
    encOut_ = true;

    state_ = ST_NEWKEYS;
    return true;
  }

  // 共有鍵から用途別（IV・暗号鍵・MAC鍵）の鍵を導出
  void derive(char x, const uint8_t* H, uint8_t* out) {
    mbedtls_sha256_context sc;
    mbedtls_sha256_init(&sc);
    mbedtls_sha256_starts(&sc, 0);
    mbedtls_sha256_update(&sc, kMpint_, kMpintLen_);
    mbedtls_sha256_update(&sc, H, 32);
    mbedtls_sha256_update(&sc, (const uint8_t*)&x, 1);
    mbedtls_sha256_update(&sc, sessionId_, 32);
    mbedtls_sha256_finish(&sc, out);
    mbedtls_sha256_free(&sc);
  }

  // ---------- メッセージ処理 ----------
  // 処理済み分のウィンドウ拡大をクライアントへ通知
  void flushAdjust() {
    if (pendingAdjust_ == 0 || !chOpen_) return;
    Wr w(pl_, 32);
    w.u8(SSH_MSG_CHANNEL_WINDOW_ADJUST);
    w.u32(chPeer_);
    w.u32((uint32_t)pendingAdjust_);
    sendPacket(pl_, w.n);
    ourWindow_ += pendingAdjust_;
    pendingAdjust_ = 0;
  }

  // 受信パケットをメッセージ種別ごとに処理
  bool handlePacket(const uint8_t* d, size_t len) {
    uint8_t type = d[0];

    switch (type) {
      case SSH_MSG_IGNORE:
      case SSH_MSG_DEBUG:
      case SSH_MSG_UNIMPLEMENTED:
        return true;
      case SSH_MSG_DISCONNECT:
        end();
        return false;
      case SSH_MSG_KEXINIT:
        return handleKexInit(d, len);
      case SSH_MSG_KEX_ECDH_INIT:
        if (state_ != ST_KEXECDH) return false;
        return handleEcdhInit(d, len);
      case SSH_MSG_NEWKEYS:
        if (state_ != ST_NEWKEYS) return false;
        mbedtls_aes_setkey_enc(&aesIn_, pKeyIn_, 128);
        memcpy(ncIn_, pIvIn_, 16);
        offIn_ = 0;
        memcpy(macKeyIn_, pMacIn_, 32);
        encIn_ = true;
        state_ = ST_RUNNING;
        ourKexSent_ = false;  // 次回の再鍵交換に備える
        return true;
      default:
        break;
    }

    if (state_ != ST_RUNNING) return false;

    if (type == SSH_MSG_SERVICE_REQUEST) {
      Rd r(d, len);
      r.u8();
      String name = r.strS();
      if (r.err || name != "ssh-userauth") {
        disconnect(7, "Service not available");
        return false;
      }
      Wr w(pl_, 64);
      w.u8(SSH_MSG_SERVICE_ACCEPT);
      w.str(name.c_str());
      return sendPacket(pl_, w.n);
    }

    if (type == SSH_MSG_USERAUTH_REQUEST) return handleAuth(d, len);

    if (!authed_) {
      disconnect(2, "Not authenticated");
      return false;
    }

    switch (type) {
      case SSH_MSG_GLOBAL_REQUEST: {
        Rd r(d, len);
        r.u8();
        r.strS();
        bool want = r.u8() != 0;
        if (want) return sendSimple(SSH_MSG_REQUEST_FAILURE);
        return true;
      }
      case SSH_MSG_CHANNEL_OPEN:
        return handleChannelOpen(d, len);
      case SSH_MSG_CHANNEL_REQUEST:
        return handleChannelRequest(d, len);
      case SSH_MSG_CHANNEL_WINDOW_ADJUST: {
        Rd r(d, len);
        r.u8();
        r.u32();
        uint32_t add = r.u32();
        if (r.err) return false;
        uint64_t w = (uint64_t)peerWindow_ + add;
        peerWindow_ = w > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)w;
        return true;
      }
      case SSH_MSG_CHANNEL_DATA: {
        Rd r(d, len);
        r.u8();
        r.u32();
        size_t dl;
        const uint8_t* data = r.str(dl);
        if (r.err || !chOpen_) return false;
        if (dl > ourWindow_ || chLen + dl > chCap_) {
          Serial.println("SSH: channel window violated");
          return false;
        }
        memcpy(chBuf + chLen, data, dl);
        chLen += dl;
        ourWindow_ -= dl;
        return true;
      }
      case SSH_MSG_CHANNEL_EXTENDED_DATA:
      case SSH_MSG_CHANNEL_EOF:
      case SSH_MSG_CHANNEL_SUCCESS:
      case SSH_MSG_CHANNEL_FAILURE:
        return true;
      case SSH_MSG_CHANNEL_CLOSE: {
        if (chOpen_) {
          Wr w(pl_, 16);
          w.u8(SSH_MSG_CHANNEL_CLOSE);
          w.u32(chPeer_);
          sendPacket(pl_, w.n);
          chOpen_ = false;
        }
        end();
        return false;
      }
      default: {
        // 未対応メッセージ
        Wr w(pl_, 16);
        w.u8(SSH_MSG_UNIMPLEMENTED);
        w.u32(seqIn_ - 1);
        return sendPacket(pl_, w.n);
      }
    }
  }

  // 文字列の定時間比較
  static bool constEq(const String& a, const char* b) {
    size_t la = a.length(), lb = strlen(b);
    uint8_t diff = (la != lb);
    size_t n = la < lb ? la : lb;
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)a[i] ^ (uint8_t)b[i];
    return diff == 0;
  }

  // パスワード認証の処理
  bool handleAuth(const uint8_t* d, size_t len) {
    Rd r(d, len);
    r.u8();
    String user = r.strS();
    String service = r.strS();
    String method = r.strS();
    if (r.err) return false;
    if (authed_) return sendSimple(SSH_MSG_USERAUTH_SUCCESS);

    bool ok = false;
    if (method == "password" && service == "ssh-connection") {
      r.u8();  // 変更フラグ
      String pw = r.strS();
      if (r.err) return false;
      bool u = constEq(user, sftpUser.c_str());
      bool p = constEq(pw, sftpPassword.c_str());
      ok = u && p;
    }
    if (ok) {
      authed_ = true;
      Serial.printf("SSH: user '%s' authenticated\n", user.c_str());
      return sendSimple(SSH_MSG_USERAUTH_SUCCESS);
    }
    if (method == "password") {
      Serial.printf("SSH: authentication failed for user '%s'\n", user.c_str());
      if (++authFails_ >= 5) {
        disconnect(2, "Too many authentication failures");
        return false;
      }
      delay(500);  // 総当たり対策
    }
    Wr w(pl_, 64);
    w.u8(SSH_MSG_USERAUTH_FAILURE);
    w.str("password");
    w.u8(0);
    return sendPacket(pl_, w.n);
  }

  // チャネルを開く（sessionを1本だけ許可）
  bool handleChannelOpen(const uint8_t* d, size_t len) {
    Rd r(d, len);
    r.u8();
    String type = r.strS();
    uint32_t sender = r.u32();
    uint32_t window = r.u32();
    uint32_t maxPkt = r.u32();
    if (r.err) return false;
    if (type == "session" && !chOpen_) {
      chOpen_ = true;
      sftpStarted_ = false;
      chPeer_ = sender;
      peerWindow_ = window;
      peerMaxPkt_ = maxPkt;
      chLen = 0;
      pendingAdjust_ = 0;
      ourWindow_ = (uint32_t)chCap_;
      Wr w(pl_, 32);
      w.u8(SSH_MSG_CHANNEL_OPEN_CONFIRMATION);
      w.u32(sender);
      w.u32(0);
      w.u32((uint32_t)chCap_);
      w.u32(32768);
      return sendPacket(pl_, w.n);
    }
    Wr w(pl_, 64);
    w.u8(SSH_MSG_CHANNEL_OPEN_FAILURE);
    w.u32(sender);
    w.u32(1);  // administratively prohibited
    w.str("Only one session channel is supported");
    w.str("");
    return sendPacket(pl_, w.n);
  }

  // チャネル要求の処理（subsystem "sftp" のみ許可）
  bool handleChannelRequest(const uint8_t* d, size_t len) {
    Rd r(d, len);
    r.u8();
    r.u32();
    String type = r.strS();
    bool want = r.u8() != 0;
    if (r.err || !chOpen_) return false;
    bool ok = false;
    if (type == "subsystem") {
      String name = r.strS();
      if (!r.err && name == "sftp") {
        sftpStarted_ = true;
        ok = true;
        Serial.println("SSH: SFTP subsystem started");
      }
    }
    if (!want) return true;
    Wr w(pl_, 16);
    w.u8(ok ? SSH_MSG_CHANNEL_SUCCESS : SSH_MSG_CHANNEL_FAILURE);
    w.u32(chPeer_);
    return sendPacket(pl_, w.n);
  }

  // ---------- メンバー ----------
  WiFiClient cli_;
  bool active_ = false;
  State state_ = ST_VERSION;
  unsigned long startMs_ = 0;
  String versionLine_, vc_, vs_;

  uint8_t* rx_ = nullptr;
  uint8_t* tx_ = nullptr;
  uint8_t* pl_ = nullptr;
  uint8_t* kexC_ = nullptr;
  uint8_t kexS_[512];
  size_t rxLen_ = 0, kexCLen_ = 0, kexSLen_ = 0;
  bool rxHdr_ = false;
  uint32_t rxPktLen_ = 0;
  uint32_t seqIn_ = 0, seqOut_ = 0;
  bool discardNext_ = false, ourKexSent_ = false, haveSession_ = false;

  bool encIn_ = false, encOut_ = false;
  mbedtls_aes_context aesIn_, aesOut_;
  uint8_t ncIn_[16], sbIn_[16], ncOut_[16], sbOut_[16];
  size_t offIn_ = 0, offOut_ = 0;
  uint8_t macKeyIn_[32], macKeyOut_[32];
  uint8_t pIvIn_[16], pKeyIn_[16], pMacIn_[32];
  mbedtls_md_context_t md_;
  uint8_t sessionId_[32];
  uint8_t kMpint_[40];
  size_t kMpintLen_ = 0;

  bool authed_ = false;
  int authFails_ = 0;

  bool chOpen_ = false, sftpStarted_ = false;
  uint32_t chPeer_ = 0, peerWindow_ = 0, peerMaxPkt_ = 0;
  uint32_t ourWindow_ = 0;
  size_t pendingAdjust_ = 0;
  size_t chCap_ = 0;
};

#endif  // SSH_SERVER_H
