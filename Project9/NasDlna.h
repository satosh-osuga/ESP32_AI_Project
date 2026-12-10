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
// body が nullptr なら GET、あれば Browse の SOAP を POST する
static bool dlnaHttp(const String& url, const String* body, String& out) {
  HTTPClient http;
  http.setConnectTimeout(NAS_TIMEOUT_S * 1000);
  http.setTimeout(NAS_TIMEOUT_S * 1000);
  http.setUserAgent("ESP32-Player");
  if (!http.begin(url)) return false;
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
    return false;
  }
  out = http.getString();
  http.end();
  return out.length() > 0;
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

// 1つのコンテナーの直下を全件（ページごとに）読む。サブコンテナーは subs へ、MP3は tracks へ（nullptrなら集めない）
static bool dlnaList(const String& id, const String& label, std::vector<DlnaChild>& subs, std::vector<NasTrack>* tracks) {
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
    if (!dlnaHttp(dlnaBase + dlnaControl, &body, resp)) {
      nasLastError = "DLNA: Browse failed (" + id + ")";
      return false;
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
  return true;
}

static int dlnaFolderCount = 0;  // 曲があったフォルダーの数（DLNA_MAX_FOLDERS の判定用）

static bool dlnaFolderLimitReached() { return nasConfig.dlnaMaxFolders > 0 && dlnaFolderCount >= nasConfig.dlnaMaxFolders; }

static void dlnaWalk(const String& id, const String& label, int depth, std::vector<NasTrack>& out) {
  std::vector<DlnaChild> subs;
  const size_t before = out.size();
  if (!dlnaList(id, label, subs, &out)) return;  // 読めないフォルダは飛ばして続ける
  if (out.size() > before) dlnaFolderCount++;
  if (depth >= DLNA_MAX_DEPTH) return;
  for (const DlnaChild& sub : subs) {
    if ((int)out.size() >= NAS_MAX_TRACKS || dlnaFolderLimitReached()) break;
    dlnaWalk(sub.id, (label.length() ? label + "/" : String()) + dlnaSafeTitle(sub.title), depth + 1, out);
  }
}

// 「A/B/C」の形のコンテナー名を、ルート（ID "0"）からたどってIDを調べる。"id:64" ならIDを直接指定
static bool dlnaFindContainer(const String& path, String& id) {
  if (path.startsWith("id:")) {
    id = path.substring(3);
    return id.length() > 0;
  }
  id = "0";
  int pos = 0;
  while (pos <= (int)path.length()) {
    int slash = path.indexOf('/', pos);
    String name = path.substring(pos, slash < 0 ? path.length() : slash);
    pos = slash < 0 ? path.length() + 1 : slash + 1;
    if (!name.length()) continue;
    std::vector<DlnaChild> subs;
    if (!dlnaList(id, "", subs, nullptr)) return false;
    bool found = false;
    for (const DlnaChild& s : subs) {
      if (s.title.equalsIgnoreCase(name)) {
        id = s.id;
        found = true;
        break;
      }
    }
    if (!found) return false;
  }
  return true;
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
    if (dlnaFindContainer(c, id)) {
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
  dlnaWalk(id, "", 0, out);
  if (out.empty() && nasLastError.length()) return false;
  Serial.printf("DLNA scan: %u audio files\n", (unsigned)out.size());
  return true;
}

#endif  // NAS_DLNA_H
