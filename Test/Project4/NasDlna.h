// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef NAS_DLNA_H
#define NAS_DLNA_H

// DLNA（UPnP ContentDirectory）サーバー（MiniDLNA など）のMP3を列挙する。
// NasSmb.h の中から読み込む（NasConfig、NasTrack、audioExtensionLength の定義より後）。再生タスクから呼ぶこと。
//
// 手順：サーバーの記述（rootDesc.xml）から ContentDirectory の controlURL を調べ、
// SOAP の Browse（BrowseDirectChildren）でフォルダを順にたどって、MP3の URL を集める。
// 一覧の項目は「表示用のパス<TAB>URL」。再生は URL を HttpSource で取得する。
//
// 列挙の途中で通信が途切れたとき（接続できない、時間切れ、本文が途中で切れた・空）は、
// 少し待ってもう1回だけ試し、それでも駄目なら列挙全体を失敗にする（途中までの一覧を成功として扱わない）。
// サーバーがHTTPエラーやSOAPエラーを返したフォルダーは、読めないものとして飛ばして続ける。

#include <HTTPClient.h>
#include <WiFiUdp.h>

static const int DLNA_PAGE_SIZE = 30;  // Browse 1回で受け取る件数（応答のXMLをRAMに収めるため）
static const int DLNA_MAX_DEPTH = 6;   // たどるフォルダの深さ
static String dlnaBase;                // "http://ip:port"
static String dlnaControl;             // ContentDirectory の controlURL（パス）

// ========== XML の簡易処理 ==========
static String xmlUnescape(const String& s) {
  if (s.indexOf('&') < 0) return s;
  String o;
  o.reserve(s.length());
  for (size_t i = 0; i < s.length();) {
    if (s[i] == '&') {
      if (s.startsWith("&lt;", i)) { o += '<'; i += 4; continue; }
      if (s.startsWith("&gt;", i)) { o += '>'; i += 4; continue; }
      if (s.startsWith("&amp;", i)) { o += '&'; i += 5; continue; }
      if (s.startsWith("&quot;", i)) { o += '"'; i += 6; continue; }
      if (s.startsWith("&apos;", i)) { o += '\''; i += 6; continue; }
      if (s.startsWith("&#", i)) {  // 数値参照（10進のみ）
        int semi = s.indexOf(';', i);
        if (semi > 0 && semi - i <= 6) {
          long code = s.substring(i + 2, semi).toInt();
          if (code > 0 && code < 128) { o += (char)code; i = semi + 1; continue; }
        }
      }
    }
    o += s[i++];
  }
  return o;
}

static String xmlEscape(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    if (s[i] == '&') o += "&amp;";
    else if (s[i] == '<') o += "&lt;";
    else if (s[i] == '>') o += "&gt;";
    else o += s[i];
  }
  return o;
}

// from〜to（to<0 なら末尾まで）にある最初の <tag ...>本文</tag> の本文。無ければ空
static String xmlText(const String& s, const char* tag, int from, int to) {
  int a = s.indexOf(String("<") + tag, from);
  if (a < 0 || (to >= 0 && a >= to)) return "";
  int gt = s.indexOf('>', a);
  if (gt < 0 || s[gt - 1] == '/') return "";
  int b = s.indexOf(String("</") + tag + ">", gt + 1);
  if (b < 0) return "";
  return s.substring(gt + 1, b);
}

// from〜to の中にある属性 name="..." の値
static String xmlAttr(const String& s, int from, int to, const char* name) {
  String key = String(" ") + name + "=\"";
  int a = s.indexOf(key, from);
  if (a < 0 || a >= to) return "";
  a += key.length();
  int b = s.indexOf('"', a);
  if (b < 0 || b > to) return "";
  return s.substring(a, b);
}

static bool containsNoCase(const String& text, const String& word) {
  String t = text, w = word;
  t.toLowerCase();
  w.toLowerCase();
  return t.indexOf(w) >= 0;
}

// ========== HTTP ==========
enum DlnaHttpResult {
  DLNA_HTTP_OK,
  DLNA_HTTP_SERVER_ERROR,  // サーバーがHTTPのエラーを返した（404、500 等）
  DLNA_HTTP_COMM_ERROR     // 通信の失敗：接続できない、時間切れ、本文が途中で切れた・空
};

// body が nullptr なら GET、あれば Browse の SOAP を POST する
static DlnaHttpResult dlnaHttpEx(const String& url, const String* body, String& out) {
  HTTPClient http;
  http.setConnectTimeout(NAS_TIMEOUT_S * 1000);
  http.setTimeout(NAS_TIMEOUT_S * 1000);
  http.setUserAgent("ESP32-Player");
  if (!http.begin(url)) return DLNA_HTTP_COMM_ERROR;
  int code;
  if (body) {
    http.addHeader("Content-Type", "text/xml; charset=\"utf-8\"");
    http.addHeader("SOAPACTION", "\"urn:schemas-upnp-org:service:ContentDirectory:1#Browse\"");
    code = http.POST(*body);
  } else {
    code = http.GET();
  }
  if (code != HTTP_CODE_OK) {
    Serial.printf("DLNA HTTP error %d: %s\n", code, url.c_str());
    http.end();
    return code < 0 ? DLNA_HTTP_COMM_ERROR : DLNA_HTTP_SERVER_ERROR;
  }
  const int expected = http.getSize();  // Content-Length（chunked などで分からないときは -1）
  out = http.getString();
  http.end();
  if (out.length() == 0) return DLNA_HTTP_COMM_ERROR;
  if (expected > 0 && (int)out.length() < expected) {
    Serial.printf("DLNA HTTP body truncated (%u of %d bytes): %s\n", (unsigned)out.length(), expected, url.c_str());
    return DLNA_HTTP_COMM_ERROR;
  }
  return DLNA_HTTP_OK;
}

static bool dlnaHttp(const String& url, const String* body, String& out) {
  return dlnaHttpEx(url, body, out) == DLNA_HTTP_OK;
}

// ========== サーバーの探索 ==========
// SSDP で MediaServer を探し、記述ファイルの URL（LOCATION）を返す。name が空なら最初に見つかったもの
static String dlnaDiscover(const String& name) {
  WiFiUDP udp;
  if (!udp.begin(49152 + esp_random() % 10000)) return "";
  const char* req =
    "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
    "ST: urn:schemas-upnp-org:device:MediaServer:1\r\n\r\n";
  udp.beginPacket(IPAddress(239, 255, 255, 250), 1900);
  udp.write((const uint8_t*)req, strlen(req));
  udp.endPacket();
  std::vector<String> locations;
  const unsigned long t0 = millis();
  while (millis() - t0 < 3000) {
    if (udp.parsePacket() <= 0) {
      delay(20);
      continue;
    }
    char buf[600];
    int n = udp.read(buf, sizeof(buf) - 1);
    if (n <= 0) continue;
    buf[n] = 0;
    String packet(buf), lower(buf);
    lower.toLowerCase();
    int a = lower.indexOf("location:");
    if (a < 0) continue;
    int e = packet.indexOf('\r', a);
    String loc = packet.substring(a + 9, e < 0 ? packet.length() : e);
    loc.trim();
    if (loc.length() && std::find(locations.begin(), locations.end(), loc) == locations.end()) locations.push_back(loc);
  }
  udp.stop();
  for (const String& loc : locations) {
    if (!name.length()) return loc;
    String xml;
    if (dlnaHttp(loc, nullptr, xml) && containsNoCase(xmlText(xml, "friendlyName", 0, -1), name)) return loc;
  }
  return "";
}

// 記述ファイルを読んで、dlnaBase と dlnaControl を決める
static bool dlnaResolve() {
  String loc = nasConfig.dlnaUrl;
  if (!loc.length() && !nasConfig.dlnaName.length() && nasConfig.server.length())
    loc = "http://" + nasConfig.server + ":8200/rootDesc.xml";  // MiniDLNA の標準
  if (!loc.length()) loc = dlnaDiscover(nasConfig.dlnaName);
  if (!loc.length()) {
    nasLastError = "DLNA: server not found";
    return false;
  }
  String xml;
  if (!dlnaHttp(loc, nullptr, xml)) {
    nasLastError = "DLNA: cannot read " + loc;
    return false;
  }
  int p = loc.indexOf("://");
  int slash = loc.indexOf('/', p < 0 ? 0 : p + 3);
  dlnaBase = slash < 0 ? loc : loc.substring(0, slash);
  dlnaControl = "/ctl/ContentDir";  // MiniDLNA の標準。記述に書かれていればそちらを使う
  int t = xml.indexOf("ContentDirectory");
  if (t >= 0) {
    String c = xmlUnescape(xmlText(xml, "controlURL", t, xml.indexOf("</service>", t)));
    c.trim();
    if (c.startsWith("http://")) {
      int s2 = c.indexOf('/', 7);
      dlnaBase = s2 < 0 ? c : c.substring(0, s2);
      c = s2 < 0 ? String("/") : c.substring(s2);
    }
    if (c.length()) dlnaControl = c.startsWith("/") ? c : "/" + c;
  }
  Serial.printf("DLNA server: %s%s\n", dlnaBase.c_str(), dlnaControl.c_str());
  return true;
}

// ========== Browse ==========
struct DlnaChild {
  String id, title;
};

static String dlnaSafeTitle(String t) {
  t.replace('/', '-');
  t.replace('\t', ' ');
  return t;
}

// Browse の応答が最後まで届いているか。NumberReturned があり、Result が閉じていること（空のフォルダーは正常）
static bool dlnaBrowseComplete(const String& resp) {
  if (resp.indexOf("<NumberReturned") < 0) return false;
  const int a = resp.indexOf("<Result");
  if (a < 0) return false;
  const int gt = resp.indexOf('>', a);
  if (gt < 0) return false;
  if (resp[gt - 1] == '/') return true;  // <Result/>
  return resp.indexOf("</Result>", gt) >= 0;
}

enum DlnaListResult {
  DLNA_LIST_OK,
  DLNA_LIST_SKIPPED,      // サーバーがエラーを返した（このフォルダーは読めない）
  DLNA_LIST_COMM_FAILED   // 通信の失敗（1回やり直しても駄目だった）
};

static const unsigned long DLNA_RETRY_WAIT_MS = 1500;  // 通信の失敗のあと、やり直すまでの待ち

// 1つのコンテナーの直下を全件（ページごとに）読む。サブコンテナーは subs へ、MP3は tracks へ（nullptrなら集めない）
static DlnaListResult dlnaList(const String& id, const String& label, std::vector<DlnaChild>& subs, std::vector<NasTrack>* tracks) {
  int start = 0;
  for (int page = 0; page < 200; page++) {
    String body =
      "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
      "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
      "<u:Browse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ObjectID>" + xmlEscape(id) +
      "</ObjectID><BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title,res,res@size</Filter>"
      "<StartingIndex>" + String(start) + "</StartingIndex><RequestedCount>" + String(DLNA_PAGE_SIZE) +
      "</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>";
    String resp;
    DlnaHttpResult r = DLNA_HTTP_COMM_ERROR;
    for (int attempt = 0; attempt < 2; attempt++) {  // 通信の失敗は、少し待って1回だけやり直す
      r = dlnaHttpEx(dlnaBase + dlnaControl, &body, resp);
      if (r == DLNA_HTTP_OK && !dlnaBrowseComplete(resp)) {
        Serial.printf("DLNA Browse %s: incomplete response (%u bytes)\n", id.c_str(), (unsigned)resp.length());
        r = DLNA_HTTP_COMM_ERROR;
      }
      if (r != DLNA_HTTP_COMM_ERROR) break;
      if (attempt == 0) {
        Serial.printf("DLNA Browse %s: communication failure. Retrying\n", id.c_str());
        resp = "";
        delay(DLNA_RETRY_WAIT_MS);
      }
    }
    if (r != DLNA_HTTP_OK) {
      nasLastError = String(r == DLNA_HTTP_COMM_ERROR ? "DLNA: communication failed (" : "DLNA: Browse failed (") + id + ")";
      return r == DLNA_HTTP_COMM_ERROR ? DLNA_LIST_COMM_FAILED : DLNA_LIST_SKIPPED;
    }
    const int returned = xmlText(resp, "NumberReturned", 0, -1).toInt();
    const int total = xmlText(resp, "TotalMatches", 0, -1).toInt();
    String didl = xmlUnescape(xmlText(resp, "Result", 0, -1));
    if (didl.length() == 0) Serial.printf("DLNA Browse %s: empty result: %s\n", id.c_str(), resp.substring(0, 300).c_str());
    resp = "";
    int pos = 0;
    for (;;) {
      const int c = didl.indexOf("<container ", pos), i = didl.indexOf("<item ", pos);
      if (c < 0 && i < 0) break;
      const bool isContainer = c >= 0 && (i < 0 || c < i);
      const int a = isContainer ? c : i;
      const char* close = isContainer ? "</container>" : "</item>";
      int e = didl.indexOf(close, a);
      if (e < 0) e = didl.length();
      pos = e + strlen(close);
      const int gt = didl.indexOf('>', a);
      String title = xmlUnescape(xmlText(didl, "dc:title", a, e));
      if (isContainer) {
        if (title.length() && gt > 0) subs.push_back({ xmlUnescape(xmlAttr(didl, a, gt, "id")), title });
        continue;
      }
      if (!tracks || (int)tracks->size() >= NAS_MAX_TRACKS) continue;
      const int r = didl.indexOf("<res ", a);
      if (r < 0 || r >= e) continue;
      const int rgt = didl.indexOf('>', r);
      String url = xmlUnescape(xmlText(didl, "res", a, e));
      url.trim();
      String lower = url;
      lower.toLowerCase();
      if (rgt < 0) continue;
      const String protocol = xmlAttr(didl, r, rgt, "protocolInfo");
      const bool isFlac = containsNoCase(protocol, "audio/flac") || containsNoCase(protocol, "audio/x-flac") || lower.endsWith(".flac");
      const bool isAac = containsNoCase(protocol, "audio/aac") || containsNoCase(protocol, "audio/x-aac") ||
                         containsNoCase(protocol, "audio/vnd.dlna.adts") || lower.endsWith(".aac");
      // MiniDLNA は .aac のファイルも audio/mp4（.m4a）として公開する。再生時に中身で判定する
      const bool isM4a = containsNoCase(protocol, "audio/mp4") || containsNoCase(protocol, "audio/x-m4a") || lower.endsWith(".m4a");
      if (!isFlac && !isAac && !isM4a && !containsNoCase(protocol, "audio/mpeg") && !lower.endsWith(".mp3")) continue;
      if (!url.startsWith("http://") && !url.startsWith("https://")) continue;
      bool dup = false;
      for (const NasTrack& t : *tracks) {
        if (t.path.endsWith("\t" + url)) { dup = true; break; }
      }
      if (dup) continue;
      if (!title.length()) title = "untitled";
      uint32_t size = strtoul(xmlAttr(didl, r, rgt, "size").c_str(), nullptr, 10);
      tracks->push_back({ (label.length() ? label + "/" : String()) + dlnaSafeTitle(title) + (isFlac ? ".flac\t" : isAac ? ".aac\t" : isM4a ? ".m4a\t" : ".mp3\t") + url, size, size });
    }
    start += returned;
    if (returned <= 0 || start >= total) break;
  }
  return DLNA_LIST_OK;
}

static int dlnaFolderCount = 0;  // 曲があったフォルダーの数（DLNA_MAX_FOLDERS の判定用）

static bool dlnaFolderLimitReached() { return nasConfig.dlnaMaxFolders > 0 && dlnaFolderCount >= nasConfig.dlnaMaxFolders; }

// false：通信が途切れて、列挙を続けられない（サーバーがエラーを返したフォルダーは飛ばして true）
static bool dlnaWalk(const String& id, const String& label, int depth, std::vector<NasTrack>& out) {
  std::vector<DlnaChild> subs;
  const size_t before = out.size();
  const DlnaListResult r = dlnaList(id, label, subs, &out);
  if (r == DLNA_LIST_COMM_FAILED) return false;
  if (r == DLNA_LIST_SKIPPED) return true;  // 読めないフォルダは飛ばして続ける
  if (out.size() > before) dlnaFolderCount++;
  if (depth >= DLNA_MAX_DEPTH) return true;
  for (const DlnaChild& sub : subs) {
    if ((int)out.size() >= NAS_MAX_TRACKS || dlnaFolderLimitReached()) break;
    if (!dlnaWalk(sub.id, (label.length() ? label + "/" : String()) + dlnaSafeTitle(sub.title), depth + 1, out)) return false;
  }
  return true;
}

// 「A/B/C」の形のコンテナー名を、ルート（ID "0"）からたどってIDを調べる。"id:64" ならIDを直接指定
// 戻り値：DLNA_LIST_OK 見つかった、DLNA_LIST_SKIPPED 見つからない（サーバーのエラーを含む。次の候補を試してよい）、
// DLNA_LIST_COMM_FAILED 通信の失敗（候補を進めずに、列挙全体を失敗にすること。nasLastError に内容が残る）
static DlnaListResult dlnaFindContainer(const String& path, String& id) {
  if (path.startsWith("id:")) {
    id = path.substring(3);
    return id.length() > 0 ? DLNA_LIST_OK : DLNA_LIST_SKIPPED;
  }
  id = "0";
  int pos = 0;
  while (pos <= (int)path.length()) {
    int slash = path.indexOf('/', pos);
    String name = path.substring(pos, slash < 0 ? path.length() : slash);
    pos = slash < 0 ? path.length() + 1 : slash + 1;
    if (!name.length()) continue;
    std::vector<DlnaChild> subs;
    const DlnaListResult r = dlnaList(id, "", subs, nullptr);
    if (r != DLNA_LIST_OK) return r;
    bool found = false;
    for (const DlnaChild& s : subs) {
      if (s.title.equalsIgnoreCase(name)) {
        id = s.id;
        found = true;
        break;
      }
    }
    if (!found) return DLNA_LIST_SKIPPED;
  }
  return DLNA_LIST_OK;
}

// DLNA_FOLDER 以下のMP3を、サーバーの並び順で列挙する
static bool dlnaScan(std::vector<NasTrack>& out) {
  nasLastError = "";
  if (!dlnaResolve()) return false;
  std::vector<String> candidates;
  if (nasConfig.dlnaFolder.length()) {
    candidates.push_back(nasConfig.dlnaFolder);
  } else {  // 指定が無ければ、MiniDLNA の音楽のフォルダー表示を探す
    candidates.push_back("Folders");  // 音楽だけのサーバー（ルート直下）
    candidates.push_back("Music/Folders");
    candidates.push_back("Browse Folders");
    candidates.push_back("All Music");
    candidates.push_back("Music/All Music");
    candidates.push_back("Music");
  }
  String id;
  bool found = false;
  for (const String& c : candidates) {
    const DlnaListResult r = dlnaFindContainer(c, id);
    if (r == DLNA_LIST_COMM_FAILED) {  // 一瞬の通信の失敗で、別の候補のフォルダーの一覧を作らない
      Serial.println(nasLastError);
      return false;
    }
    if (r == DLNA_LIST_OK) {
      Serial.printf("DLNA folder: %s (id %s)\n", c.c_str(), id.c_str());
      found = true;
      nasLastError = "";
      break;
    }
  }
  if (!found) {
    if (!nasLastError.length()) nasLastError = "DLNA: folder not found";
    Serial.println(nasLastError);
    return false;
  }
  dlnaFolderCount = 0;
  if (!dlnaWalk(id, "", 0, out)) {  // 途中で通信が途切れた：一部しか列挙できていないので失敗にする
    Serial.println(nasLastError);
    return false;
  }
  if (out.empty() && nasLastError.length()) return false;
  Serial.printf("DLNA scan: %u audio files\n", (unsigned)out.size());
  return true;
}

#endif  // NAS_DLNA_H
