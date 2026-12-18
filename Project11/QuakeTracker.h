// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef QUAKE_TRACKER_H
#define QUAKE_TRACKER_H

// 地震情報の報を地震ごとにまとめ、画面に出すかを判定する（通信や画面には触らない）。

#include <Arduino.h>
#include "QuakeParser.h"
#include "Settings.h"

// 1つの地震。発生時刻が同じ報を、同じ地震の続報とみなしてまとめたもの。不明な項目は QuakeReport と同じ
struct Quake {
  int64_t time = 0;
  char name[sizeof(QuakeReport::name)] = "";
  float magnitude = -1;
  int16_t depth = -1;
  int16_t scale = -1;
  Tsunami tsunami = TSUNAMI_UNKNOWN;
};

static bool sameQuake(const Quake& a, const Quake& b) {
  return a.time == b.time && strcmp(a.name, b.name) == 0 && a.magnitude == b.magnitude && a.depth == b.depth &&
         a.scale == b.scale && a.tsunami == b.tsunami;
}

// 画面に出す条件
static bool quakeMatches(const Quake& q) {
  return q.scale >= QUAKE_MIN_SCALE || q.magnitude >= QUAKE_MIN_MAGNITUDE - 0.001f;  // しきい値ちょうどを、小数の誤差で落とさない
}

static bool tsunamiAlert(const Quake& q) { return q.tsunami >= TSUNAMI_WATCH; }

// ---------- 受け取った報 ----------
static const int QUAKE_HISTORY_MAX = 32;  // 覚えておく報の数（1回の取得の件数より多くする）

class QuakeHistory {
public:
  // 報を加える。すでにある報（id が同じ）や、入りきらない古い報なら false
  bool add(const QuakeReport& r) {
    for (int i = 0; i < count; i++) {
      if (strcmp(reports[i].id, r.id) == 0) return false;
    }
    int at = count;
    while (at > 0 && strcmp(reports[at - 1].received, r.received) > 0) at--;
    if (count == QUAKE_HISTORY_MAX) {  // 一番古い報を捨てる
      if (at == 0) return false;
      memmove(reports, reports + 1, (count - 1) * sizeof(reports[0]));
      count--;
      at--;
    }
    memmove(reports + at + 1, reports + at, (count - at) * sizeof(reports[0]));
    reports[at] = r;
    count++;
    return true;
  }

  // 報を地震ごとにまとめる。out は QUAKE_HISTORY_MAX 個ぶん。戻り値は地震の数（順番は決まっていない）
  int quakes(Quake* out) const {
    int n = 0;
    for (int i = 0; i < count; i++) {  // 古い報から順に、はっきりした値で上書きする
      const QuakeReport& r = reports[i];
      int at = 0;
      while (at < n && out[at].time != r.time) at++;
      if (at == n) {
        out[n] = Quake();
        out[n++].time = r.time;
      }
      Quake& q = out[at];
      if (r.name[0]) strlcpy(q.name, r.name, sizeof(q.name));
      if (r.magnitude >= 0) q.magnitude = r.magnitude;
      if (r.depth >= 0) q.depth = r.depth;
      if (r.scale >= 0) q.scale = r.scale;
      // 震源の情報の後に、津波が「調査中」の震度速報が届くことがある。はっきりした値は消さない
      if (r.tsunami >= TSUNAMI_NONE || r.tsunami > q.tsunami) q.tsunami = r.tsunami;
    }
    return n;
  }

private:
  QuakeReport reports[QUAKE_HISTORY_MAX];  // 受け付けた時刻の古い順
  int count = 0;
};

// 一番新しい地震の番号。matchingOnly なら、画面に出す条件に合うものだけから選ぶ。無ければ -1
static int newestQuake(const Quake* quakes, int count, bool matchingOnly) {
  int best = -1;
  for (int i = 0; i < count; i++) {
    if (matchingOnly && !quakeMatches(quakes[i])) continue;
    if (best < 0 || quakes[i].time > quakes[best].time) best = i;
  }
  return best;
}

// ---------- 自動で表示するかの判定 ----------
enum QuakeAction {
  QUAKE_KEEP,    // 何もしない
  QUAKE_OPEN,    // 地震の画面を出す（出ていれば、その地震に替える）
  QUAKE_UPDATE,  // 表示中の地震の内容だけを更新する
  QUAKE_EXTEND,  // 内容を更新し、表示時間を数え直す
};

class QuakeAlerts {
public:
  // now は今の時刻（UNIX 時刻）、shown は表示中の地震（無ければ nullptr）。KEEP 以外なら、表示する地震を out に入れる
  QuakeAction decide(const Quake* quakes, int count, int64_t now, const Quake* shown, Quake& out) {
    int best = -1;
    for (int i = 0; i < count; i++) {
      const Quake& q = quakes[i];
      if (!recent(q, now) || !quakeMatches(q) || !pending(q)) continue;
      if (shown && q.time <= shown->time) continue;  // 表示中の地震より新しいものだけ
      if (best < 0 || q.time > quakes[best].time) best = i;
    }
    if (best >= 0) {
      // 同時に見つかった、より古い地震は出さない。ただし津波注意報などが出ていれば、この地震の表示が終わってから出す
      for (int i = 0; i < count; i++) {
        const Quake& q = quakes[i];
        if (q.time < quakes[best].time && recent(q, now) && quakeMatches(q) && !find(q.time)) record(q, false);
      }
      out = quakes[best];
      record(out, tsunamiAlert(out));
      return QUAKE_OPEN;
    }
    for (int i = 0; shown && i < count; i++) {
      const Quake& q = quakes[i];
      if (q.time != shown->time || sameQuake(q, *shown)) continue;
      const bool important = pending(q);
      out = q;
      record(q, tsunamiAlert(q));
      return important ? QUAKE_EXTEND : QUAKE_UPDATE;
    }
    return QUAKE_KEEP;
  }

  // 表示したことを覚える。alert は、津波注意報などを表示したか
  void record(const Quake& q, bool alert) {
    Record* r = find(q.time);
    if (!r) {  // 空きか、一番古い地震の場所を使う
      r = &records[0];
      for (Record& other : records) {
        if (other.time < r->time) r = &other;
      }
      *r = { q.time, -1, false };
    }
    r->scale = max(r->scale, q.scale);
    r->alert = r->alert || alert;
  }

private:
  struct Record {
    int64_t time;   // 0 なら空き
    int16_t scale;  // 表示した最大震度
    bool alert;     // 津波注意報などを表示した
  };
  Record records[16] = {};

  Record* find(int64_t time) {
    for (Record& r : records) {
      if (r.time == time) return &r;
    }
    return nullptr;
  }

  // 発生から間もない（時計のずれで、少し先の時刻になるのは許す）
  static bool recent(const Quake& q, int64_t now) { return now - q.time <= QUAKE_MAX_AGE_S && q.time - now <= 300; }

  // まだ表示していないか、表示した後に最大震度が上がった・津波注意報などが出た
  bool pending(const Quake& q) {
    const Record* r = find(q.time);
    return !r || q.scale > r->scale || (tsunamiAlert(q) && !r->alert);
  }
};

#endif  // QUAKE_TRACKER_H
