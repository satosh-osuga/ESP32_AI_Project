#ifndef TLS_SERVER_H
#define TLS_SERVER_H

#include <WiFi.h>
#include <Preferences.h>
#include <errno.h>
#include <lwip/sockets.h>
#include "mbedtls/ssl.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/error.h"
#include "psa/crypto.h"      // 鍵生成・乱数・ハッシュはPSA Crypto API（esp32コア4.x / mbedTLS 4）

// 自己署名証明書（ECDSA P-256）。初回起動時に生成してNVSに保存する。
static mbedtls_ssl_config tlsConf;
static mbedtls_x509_crt tlsCert;
static mbedtls_pk_context tlsKey;

static void tlsLogError(const char* what, int ret) {
  char buf[100];
  mbedtls_strerror(ret, buf, sizeof(buf));
  Serial.printf("TLS: %s failed: -0x%04X %s\n", what, (unsigned)-ret, buf);
}

static bool tlsGenerateCert(String& certPem, String& keyPem) {
  Serial.println("TLS: generating self-signed certificate (first boot)...");
  mbedtls_pk_context pk;
  mbedtls_x509write_cert wc;
  mbedtls_pk_init(&pk);
  mbedtls_x509write_crt_init(&wc);
  static char certBuf[2048];
  static char keyBuf[2048];
  bool ok = false;
  int ret;

  do {
    // PSAで鍵を作り、PEMに書き出せるようにpkへ複製する
    psa_key_attributes_t attr = psa_key_attributes_init();
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&attr, 256);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDSA(PSA_ALG_ANY_HASH));
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_VERIFY_HASH | PSA_KEY_USAGE_EXPORT);
    psa_key_id_t keyId = 0;
    psa_status_t st = psa_generate_key(&attr, &keyId);
    if (st != PSA_SUCCESS) { tlsLogError("generate_key", (int)st); break; }
    ret = mbedtls_pk_copy_from_psa(keyId, &pk);
    psa_destroy_key(keyId);
    if (ret != 0) { tlsLogError("pk_copy_from_psa", ret); break; }

    unsigned char serial[8];
    if ((st = psa_generate_random(serial, sizeof(serial))) != PSA_SUCCESS) { tlsLogError("random", (int)st); break; }
    serial[0] &= 0x7F;
    serial[0] |= 0x01;

    mbedtls_x509write_crt_set_version(&wc, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&wc, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&wc, &pk);
    mbedtls_x509write_crt_set_issuer_key(&wc, &pk);
    if ((ret = mbedtls_x509write_crt_set_serial_raw(&wc, serial, sizeof(serial))) != 0) { tlsLogError("set_serial", ret); break; }
    // 本機にRTCが無いため、固定の長期有効期間にする
    if ((ret = mbedtls_x509write_crt_set_validity(&wc, "20240101000000", "20640101000000")) != 0) { tlsLogError("set_validity", ret); break; }
    if ((ret = mbedtls_x509write_crt_set_subject_name(&wc, "CN=ESP32-S3 FTPS,O=ESP32_AI_Project")) != 0) { tlsLogError("set_subject", ret); break; }
    if ((ret = mbedtls_x509write_crt_set_issuer_name(&wc, "CN=ESP32-S3 FTPS,O=ESP32_AI_Project")) != 0) { tlsLogError("set_issuer", ret); break; }
    if ((ret = mbedtls_x509write_crt_set_basic_constraints(&wc, 0, -1)) != 0) { tlsLogError("basic_constraints", ret); break; }

    if ((ret = mbedtls_x509write_crt_pem(&wc, (unsigned char*)certBuf, sizeof(certBuf))) != 0) { tlsLogError("crt_pem", ret); break; }
    if ((ret = mbedtls_pk_write_key_pem(&pk, (unsigned char*)keyBuf, sizeof(keyBuf))) != 0) { tlsLogError("key_pem", ret); break; }

    certPem = certBuf;
    keyPem = keyBuf;
    ok = true;
  } while (false);

  mbedtls_x509write_crt_free(&wc);
  mbedtls_pk_free(&pk);
  return ok;
}

static bool tlsParseCert(const String& certPem, const String& keyPem) {
  mbedtls_x509_crt_free(&tlsCert);
  mbedtls_pk_free(&tlsKey);
  mbedtls_x509_crt_init(&tlsCert);
  mbedtls_pk_init(&tlsKey);
  if (certPem.length() == 0 || keyPem.length() == 0) return false;
  if (mbedtls_x509_crt_parse(&tlsCert, (const unsigned char*)certPem.c_str(), certPem.length() + 1) != 0) return false;
  if (mbedtls_pk_parse_key(&tlsKey, (const unsigned char*)keyPem.c_str(), keyPem.length() + 1, nullptr, 0) != 0) return false;
  return true;
}

// 初期化。成功時、証明書のSHA-256フィンガープリントを fingerprint に返す。
static bool tlsInit(String& fingerprint) {
  psa_status_t st = psa_crypto_init();  // TLSの乱数もPSAが供給する
  if (st != PSA_SUCCESS) {
    tlsLogError("psa_crypto_init", (int)st);
    return false;
  }
  int ret;
  mbedtls_ssl_config_init(&tlsConf);
  mbedtls_x509_crt_init(&tlsCert);
  mbedtls_pk_init(&tlsKey);

  Preferences prefs;
  if (!prefs.begin("ftps", false)) {
    Serial.println("TLS: NVS open failed");
    return false;
  }
  String certPem = prefs.getString("cert", "");
  String keyPem = prefs.getString("key", "");

  if (!tlsParseCert(certPem, keyPem)) {
    if (!tlsGenerateCert(certPem, keyPem)) {
      prefs.end();
      return false;
    }
    prefs.putString("cert", certPem);
    prefs.putString("key", keyPem);
    if (!tlsParseCert(certPem, keyPem)) {
      Serial.println("TLS: generated certificate could not be parsed");
      prefs.end();
      return false;
    }
  }
  prefs.end();

  if ((ret = mbedtls_ssl_config_defaults(&tlsConf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT)) != 0) {
    tlsLogError("ssl_config_defaults", ret);
    return false;
  }
  mbedtls_ssl_conf_min_tls_version(&tlsConf, MBEDTLS_SSL_VERSION_TLS1_2);
  mbedtls_ssl_conf_authmode(&tlsConf, MBEDTLS_SSL_VERIFY_NONE);
  if ((ret = mbedtls_ssl_conf_own_cert(&tlsConf, &tlsCert, &tlsKey)) != 0) {
    tlsLogError("conf_own_cert", ret);
    return false;
  }

  unsigned char hash[32];
  size_t hashLen = 0;
  if ((st = psa_hash_compute(PSA_ALG_SHA_256, tlsCert.raw.p, tlsCert.raw.len, hash, sizeof(hash), &hashLen)) != PSA_SUCCESS) {
    tlsLogError("fingerprint", (int)st);
    return false;
  }
  fingerprint = "";
  for (int i = 0; i < 32; i++) {
    char h[4];
    snprintf(h, sizeof(h), i == 0 ? "%02X" : ":%02X", hash[i]);
    fingerprint += h;
  }
  return true;
}

// TLSで保護された1本のTCP接続（FTPの制御接続・データ接続の両方に使う）
class TlsStream {
 public:
  ~TlsStream() { stop(); }

  // 受け付けたソケットに対してTLSハンドシェイクを行う（サーバー側）
  bool accept(WiFiClient client, unsigned long timeoutMs) {
    stop();
    sock_ = client;
    sock_.setNoDelay(true);
    fd_ = sock_.fd();
    mbedtls_ssl_init(&ssl_);
    inited_ = true;

    int ret = mbedtls_ssl_setup(&ssl_, &tlsConf);
    if (ret != 0) {
      tlsLogError("ssl_setup", ret);
      stop();
      return false;
    }
    mbedtls_ssl_set_bio(&ssl_, &fd_, bioSend, bioRecv, nullptr);

    unsigned long start = millis();
    while ((ret = mbedtls_ssl_handshake(&ssl_)) != 0) {
      if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
        tlsLogError("handshake", ret);
        stop();
        return false;
      }
      if (millis() - start > timeoutMs) {
        Serial.println("TLS: handshake timed out");
        stop();
        return false;
      }
      delay(1);
    }
    active_ = true;
    return true;
  }

  bool connected() const { return active_; }

  // 戻り値: >0 受信バイト数 / 0 データ無し / -1 切断・エラー
  int read(uint8_t* buf, size_t len) {
    if (!active_) return -1;
    int ret = mbedtls_ssl_read(&ssl_, buf, len);
    if (ret > 0) return ret;
    if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) return 0;
    active_ = false;
    return -1;
  }

  // 全バイト送信するか、タイムアウト・エラーまで繰り返す。戻り値は送信できたバイト数。
  size_t write(const uint8_t* buf, size_t len, unsigned long idleTimeoutMs = 10000) {
    size_t sent = 0;
    unsigned long lastProgress = millis();
    while (active_ && sent < len) {
      int ret = mbedtls_ssl_write(&ssl_, buf + sent, len - sent);
      if (ret > 0) {
        sent += ret;
        lastProgress = millis();
      } else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
        if (millis() - lastProgress > idleTimeoutMs) {
          active_ = false;
          break;
        }
        delay(1);
      } else {
        active_ = false;
        break;
      }
    }
    return sent;
  }

  size_t print(const String& s) { return write((const uint8_t*)s.c_str(), s.length()); }

  void stop() {
    if (inited_) {
      if (active_) {
        mbedtls_ssl_close_notify(&ssl_);
      }
      mbedtls_ssl_free(&ssl_);
      inited_ = false;
    }
    active_ = false;
    if (sock_) sock_.stop();
  }

 private:
  static int bioSend(void* ctx, const unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    int r = ::send(fd, buf, len, MSG_DONTWAIT);
    if (r >= 0) return r;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_WRITE;
    return MBEDTLS_ERR_SSL_CONN_EOF;
  }

  static int bioRecv(void* ctx, unsigned char* buf, size_t len) {
    int fd = *(int*)ctx;
    int r = ::recv(fd, buf, len, MSG_DONTWAIT);
    if (r > 0) return r;
    if (r == 0) return MBEDTLS_ERR_SSL_CONN_EOF;
    if (errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_READ;
    return MBEDTLS_ERR_SSL_CONN_EOF;
  }

  WiFiClient sock_;
  mbedtls_ssl_context ssl_;
  int fd_ = -1;
  bool inited_ = false;
  bool active_ = false;
};

#endif  // TLS_SERVER_H
