// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SEEK_H
#define SEEK_H

// 曲の再生位置と、シーク（途中からの再生）に使う情報の解析。
// Player.h の中（AudioOut.h より後）で読み込む。
// 再生位置は「基準の時刻」＋「基準から出力したフレーム数」で求める（一時停止中は進まない）。
// 解析の関数は再生タスクだけが呼ぶ。位置の状態は posMux で保護し、メインループ（Web API）からも読み書きする。

#include <esp_heap_caps.h>

// ========== 再生位置とシークの依頼 ==========
static portMUX_TYPE posMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t posBaseMs = 0;      // posStartFrame を出力したときの曲の位置
static uint32_t posStartFrame = 0;  // 基準にする出力フレーム番号
static uint32_t posDurationMs = 0;  // 曲の長さ（0: 不明）
static bool posSeekable = false;
static uint32_t posTrackId = 0;     // 曲を始めるたびに増やす（前の曲へのシーク依頼を捨てるため）
static int32_t seekRequestMs = -1;  // シークの依頼（-1: なし）
static uint32_t seekRequestNo = 0;  // 処理中に新しい依頼が来たことを調べる番号

// 次の曲を始める前に呼ぶ（出力のバッファは空であること）
static void positionNewTrack() {
  portENTER_CRITICAL(&posMux);
  posTrackId++;
  posBaseMs = 0;
  posStartFrame = pcmHead.load();
  posDurationMs = 0;
  posSeekable = false;
  seekRequestMs = -1;
  portEXIT_CRITICAL(&posMux);
}

static void positionSetLength(uint32_t durationMs, bool seekable) {
  portENTER_CRITICAL(&posMux);
  posDurationMs = durationMs;
  posSeekable = seekable && durationMs > 0;
  if (!posSeekable) seekRequestMs = -1;
  portEXIT_CRITICAL(&posMux);
}

// 位置の基準を置き直す（出力のバッファを空にした直後に呼ぶ）
static void positionRestart(uint32_t ms) {
  portENTER_CRITICAL(&posMux);
  posBaseMs = ms;
  posStartFrame = pcmHead.load();
  portEXIT_CRITICAL(&posMux);
}

// シークの依頼を調べる（無ければ -1）
static int32_t seekPending(uint32_t& no) {
  portENTER_CRITICAL(&posMux);
  const int32_t ms = seekRequestMs;
  no = seekRequestNo;
  portEXIT_CRITICAL(&posMux);
  return ms;
}

// 依頼を処理し終えた（その間に新しい依頼が来ていれば残す）
static void seekFinished(uint32_t no) {
  portENTER_CRITICAL(&posMux);
  if (no == seekRequestNo) seekRequestMs = -1;
  portEXIT_CRITICAL(&posMux);
}

// 曲の位置の指定（Web API）。trackId が今の曲と違う場合や、シークできない曲では何もしない
void playerSeek(int32_t ms, uint32_t trackId) {
  portENTER_CRITICAL(&posMux);
  if (ms >= 0 && posSeekable && trackId == posTrackId) {
    const uint32_t last = posDurationMs > 1000 ? posDurationMs - 1000 : 0;
    seekRequestMs = (int32_t)min((uint32_t)ms, last);
    seekRequestNo++;
  }
  portEXIT_CRITICAL(&posMux);
}

// 再生状態のJSONに加える項目（rate は再生中の曲のサンプリング周波数。0 はまだ出力していない）
static String positionJson(uint32_t rate) {
  portENTER_CRITICAL(&posMux);
  uint32_t ms = posBaseMs;
  const int32_t frames = (int32_t)(pcmTail.load() - posStartFrame);
  if (rate && frames > 0) ms += (uint32_t)((uint64_t)frames * 1000 / rate);
  if (seekRequestMs >= 0) ms = seekRequestMs;  // 移動中は、移動先を返す
  const uint32_t duration = posDurationMs;
  const bool seekable = posSeekable;
  const uint32_t id = posTrackId;
  portEXIT_CRITICAL(&posMux);
  if (duration && ms > duration) ms = duration;
  return ",\"pos_ms\":" + String((unsigned long)ms) + ",\"dur_ms\":" + String((unsigned long)duration) +
         ",\"seekable\":" + String(seekable ? 1 : 0) + ",\"track_id\":" + String((unsigned long)id);
}

// ========== 数値の読み出し ==========
static uint32_t readBe16(const uint8_t* p) { return ((uint32_t)p[0] << 8) | p[1]; }
static uint32_t readBe32(const uint8_t* p) { return (readBe16(p) << 16) | readBe16(p + 2); }
static uint64_t readBe64(const uint8_t* p) { return ((uint64_t)readBe32(p) << 32) | readBe32(p + 4); }

// ========== MP3（Xing/Info・VBRI ヘッダー） ==========
struct Mp3Info {
  uint32_t durationMs;  // 0: ヘッダーに無い（ビットレートから見積もる）
  uint32_t start;       // 最初のフレームのファイル内の位置
  uint32_t bytes;       // 音声のバイト数（0: 不明）
  bool hasToc;
  uint8_t toc[100];     // 時間の1%ごとの位置（bytes を256とした割合）
};

// 最初のフレーム（frame、長さ len）にある曲全体の情報を読む
static void mp3ReadInfo(const uint8_t* frame, size_t len, uint32_t hz, int channels, int samples, Mp3Info& info) {
  const bool mpeg1 = (frame[1] & 0x18) == 0x18;
  const size_t side = 4 + (mpeg1 ? (channels == 1 ? 17 : 32) : (channels == 1 ? 9 : 17));
  uint32_t frames = 0;
  if (len >= side + 8 && (memcmp(frame + side, "Xing", 4) == 0 || memcmp(frame + side, "Info", 4) == 0)) {
    const uint32_t flags = readBe32(frame + side + 4);
    size_t p = side + 8;
    if ((flags & 1) && p + 4 <= len) { frames = readBe32(frame + p); p += 4; }
    if ((flags & 2) && p + 4 <= len) { info.bytes = readBe32(frame + p); p += 4; }
    if ((flags & 4) && p + 100 <= len) {
      memcpy(info.toc, frame + p, 100);
      info.hasToc = true;
    }
  } else if (len >= 36 + 18 && memcmp(frame + 36, "VBRI", 4) == 0) {
    info.bytes = readBe32(frame + 36 + 10);
    frames = readBe32(frame + 36 + 14);
  }
  if (frames && hz) info.durationMs = (uint32_t)((uint64_t)frames * samples * 1000 / hz);
}

// ========== AAC（ADTS） ==========
// 同期語とフレーム長がそろうフレームが3つ（または終端まで）続く位置を探す。無ければ -1
static int adtsFindFrame(const uint8_t* p, size_t len, bool ended) {
  for (size_t i = 0; i + 7 <= len; i++) {
    size_t at = i;
    int n = 0;
    while (n < 3 && at + 7 <= len && p[at] == 0xFF && (p[at + 1] & 0xF6) == 0xF0) {
      const size_t size = ((size_t)(p[at + 3] & 3) << 11) | ((size_t)p[at + 4] << 3) | (p[at + 5] >> 5);
      if (size < 7) break;
      at += size;
      n++;
    }
    if (n == 3 || (ended && n > 0 && at >= len)) return (int)i;
  }
  return -1;
}

// 並んでいるフレームのバイト数とブロック数（1ブロックは1024サンプル）を足し込む。rate はヘッダーの周波数
static void adtsCount(const uint8_t* p, size_t len, bool ended, uint64_t& bytes, uint64_t& blocks, uint32_t& rate) {
  static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350 };
  int at = adtsFindFrame(p, len, ended);
  if (at < 0) return;
  while ((size_t)at + 7 <= len && p[at] == 0xFF && (p[at + 1] & 0xF6) == 0xF0) {
    const size_t size = ((size_t)(p[at + 3] & 3) << 11) | ((size_t)p[at + 4] << 3) | (p[at + 5] >> 5);
    const int index = (p[at + 2] >> 2) & 0x0F;
    if (size < 7 || at + size > len || index >= 13) break;
    bytes += size;
    blocks += (p[at + 6] & 3) + 1;
    rate = rates[index];
    at += size;
  }
}

// ========== FLAC ==========
struct FlacInfo {
  uint8_t header[42];       // "fLaC"＋STREAMINFO。途中から再生するときにデコーダへ先に渡す
  uint32_t rate, blockSize;
  int channels;
  uint64_t totalSamples;
  uint32_t firstFrame;      // 最初の音声フレームのファイル内の位置
  const uint8_t* seekTable; // SEEKTABLE の写し（PSRAM。無ければ nullptr）
  uint32_t seekPoints;
};

// ファイル先頭（p、"fLaC" から len バイト。ファイル内の位置 base）の情報を読む
static bool flacReadInfo(const uint8_t* p, size_t len, uint32_t base, FlacInfo& info) {
  if (len < 42 || (p[4] & 0x7F) != 0) return false;
  memcpy(info.header, p, 42);
  info.header[4] = 0x80;  // STREAMINFO を最後のブロックにする
  info.blockSize = readBe16(p + 10);
  info.rate = (p[18] << 12) | (p[19] << 4) | (p[20] >> 4);
  info.channels = ((p[20] >> 1) & 7) + 1;
  info.totalSamples = ((uint64_t)(p[21] & 0x0F) << 32) | readBe32(p + 22);
  // 付加情報のブロックをたどって、音声の始まりと SEEKTABLE を調べる
  size_t pos = 4;
  while (pos + 4 <= len) {
    const bool last = p[pos] & 0x80;
    const int type = p[pos] & 0x7F;
    const size_t size = ((size_t)p[pos + 1] << 16) | ((size_t)p[pos + 2] << 8) | p[pos + 3];
    if (type == 3 && size >= 18 && pos + 4 + size <= len) {
      uint8_t* copy = (uint8_t*)heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (copy) {
        memcpy(copy, p + pos + 4, size);
        info.seekTable = copy;
        info.seekPoints = size / 18;
      }
    }
    pos += 4 + size;
    if (last) break;
  }
  // 大きな画像などでバッファに収まらない場合は、分かった所までの値（実際の始まり以下）になる
  info.firstFrame = base + pos;
  return info.rate > 0;
}

// 指定した時刻のフレームがありそうなファイル内の位置（SEEKTABLE の点の間を比例で求める）
static uint32_t flacOffset(const FlacInfo& info, uint32_t ms, uint32_t fileSize) {
  const uint64_t target = (uint64_t)ms * info.rate / 1000;
  uint64_t lowSample = 0, highSample = info.totalSamples;
  uint64_t lowByte = 0, highByte = fileSize > info.firstFrame ? fileSize - info.firstFrame : 0;
  for (uint32_t i = 0; i < info.seekPoints; i++) {
    const uint8_t* s = info.seekTable + i * 18;
    const uint64_t sample = readBe64(s), offset = readBe64(s + 8);
    if (sample == UINT64_MAX || offset > highByte) continue;  // 未使用の点
    if (sample <= target) {
      lowSample = sample;
      lowByte = offset;
    } else {
      highSample = sample;
      highByte = offset;
      break;
    }
  }
  if (highSample <= lowSample || highByte < lowByte) return info.firstFrame + (uint32_t)lowByte;
  return info.firstFrame + (uint32_t)(lowByte + (highByte - lowByte) * (target - lowSample) / (highSample - lowSample));
}

// フレームの先頭を探す（ヘッダーの CRC-8 で確認する）。見つかれば位置と、そのフレームの先頭のサンプル番号を返す
static int flacFindFrame(const uint8_t* p, size_t len, const FlacInfo& info, uint64_t& sample) {
  for (size_t i = 0; i + 16 <= len; i++) {
    const uint8_t* h = p + i;
    if (h[0] != 0xFF || (h[1] & 0xFE) != 0xF8) continue;
    const int blockCode = h[2] >> 4, rateCode = h[2] & 0x0F;
    const int channelCode = h[3] >> 4, bitsCode = (h[3] >> 1) & 7;
    if (blockCode == 0 || rateCode == 15 || channelCode > 10 || bitsCode == 3 || (h[3] & 1)) continue;
    if ((channelCode < 8 ? channelCode + 1 : 2) != info.channels) continue;
    // フレーム番号またはサンプル番号（UTF-8 と同じ形式）
    int ones = 0;
    while (ones < 8 && (h[4] & (0x80 >> ones))) ones++;
    if (ones == 1 || ones == 8) continue;
    uint64_t number = h[4] & (0x7F >> ones);
    size_t n = 5;
    bool valid = true;
    for (int k = 1; k < ones; k++, n++) {
      if ((h[n] & 0xC0) != 0x80) { valid = false; break; }
      number = (number << 6) | (h[n] & 0x3F);
    }
    if (!valid) continue;
    n += blockCode == 6 ? 1 : blockCode == 7 ? 2 : 0;
    n += rateCode == 12 ? 1 : (rateCode == 13 || rateCode == 14) ? 2 : 0;
    uint8_t crc = 0;
    for (size_t k = 0; k < n; k++) {
      crc ^= h[k];
      for (int b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    }
    if (crc != h[n]) continue;
    sample = (h[1] & 1) ? number : number * info.blockSize;
    return (int)i;
  }
  return -1;
}

// ========== M4A ==========
// moov のサンプル表を使い、途中のサンプル（AACの1フレーム、ALACの1パケット）から順に取り出せるようにする
struct M4aInfo {
  uint8_t* table;  // stbl の写し（PSRAM）
  const uint8_t *stts, *stsc, *stsz, *stco;  // 各ボックスの中身（版とフラグから）
  uint32_t sttsCount, stscCount, sampleSize, sampleCount, chunkCount;
  bool co64;
  uint32_t timescale;
  uint32_t durationMs;
  bool alac;                 // false: AAC
  uint8_t alacCookie[24];
  int aacRateIndex, aacChannels;
};

struct M4aCursor {
  uint32_t sample, chunk, chunkFirstSample, stscEntry;
  uint32_t offset;  // sample のファイル内の位置
};

// 並んでいるボックスから type を探し、中身と長さを返す。partial なら、途中で切れたボックスも返す
static const uint8_t* mp4Box(const uint8_t* p, size_t len, const char* type, size_t& bodyLen, bool partial = false) {
  size_t pos = 0;
  while (pos + 8 <= len) {
    const size_t size = readBe32(p + pos);
    if (size < 8) break;
    const bool complete = size <= len - pos;
    if (memcmp(p + pos + 4, type, 4) == 0 && (complete || partial)) {
      bodyLen = (complete ? size : len - pos) - 8;
      return p + pos + 8;
    }
    if (!complete) break;
    pos += size;
  }
  return nullptr;
}

// ファイル先頭からの moov の終わりの位置（分からなければ 0）
static size_t m4aMoovEnd(const uint8_t* p, size_t len) {
  size_t pos = 0;
  while (pos + 8 <= len) {
    const size_t size = readBe32(p + pos);
    if (size < 8) break;
    if (memcmp(p + pos + 4, "moov", 4) == 0) return pos + size;
    if (size > len - pos) break;
    pos += size;
  }
  return 0;
}

// esds の記述子の長さを読む
static size_t esdsLength(const uint8_t*& p, const uint8_t* end) {
  size_t n = 0;
  for (int i = 0; i < 4 && p < end; i++) {
    const uint8_t b = *p++;
    n = (n << 7) | (b & 0x7F);
    if (!(b & 0x80)) break;
  }
  return n;
}

// AAC の設定（esds の AudioSpecificConfig）を読む。ADTS にできない形式は false
static bool m4aReadEsds(const uint8_t* p, size_t len, M4aInfo& info) {
  const uint8_t* end = p + len;
  p += 4;  // 版とフラグ
  if (p >= end || *p++ != 0x03) return false;
  esdsLength(p, end);
  if (p + 3 > end) return false;
  const uint8_t flags = p[2];
  p += 3;
  if (flags & 0x80) p += 2;
  if (flags & 0x40) p += p < end ? 1 + *p : 0;
  if (flags & 0x20) p += 2;
  if (p >= end || *p++ != 0x04) return false;
  esdsLength(p, end);
  if (p + 13 > end) return false;
  const uint8_t objectType = p[0];
  if (objectType != 0x40 && (objectType < 0x66 || objectType > 0x68)) return false;  // MP3 など
  p += 13;
  if (p >= end || *p++ != 0x05) return false;
  if (esdsLength(p, end) < 2 || p + 2 > end) return false;
  const int type = p[0] >> 3;
  info.aacRateIndex = ((p[0] & 7) << 1) | (p[1] >> 7);
  info.aacChannels = (p[1] >> 3) & 0x0F;
  // AAC-LC（2）と、その拡張の HE-AAC（5、29）
  return (type == 2 || type == 5 || type == 29) && info.aacRateIndex < 13 && info.aacChannels >= 1 && info.aacChannels <= 2;
}

// stbl の中の表を調べる。途中からの再生に使えれば true
static bool m4aReadTables(const uint8_t* p, size_t len, M4aInfo& info) {
  size_t n = 0;
  const uint8_t* b = mp4Box(p, len, "stts", n);
  if (!b || n < 8) return false;
  info.stts = b;
  info.sttsCount = readBe32(b + 4);
  if (info.sttsCount > (n - 8) / 8) return false;
  b = mp4Box(p, len, "stsc", n);
  if (!b || n < 20) return false;
  info.stsc = b;
  info.stscCount = readBe32(b + 4);
  if (info.stscCount == 0 || info.stscCount > (n - 8) / 12) return false;
  b = mp4Box(p, len, "stsz", n);
  if (!b || n < 12) return false;
  info.stsz = b;
  info.sampleSize = readBe32(b + 4);
  info.sampleCount = readBe32(b + 8);
  if (info.sampleCount == 0 || (!info.sampleSize && info.sampleCount > (n - 12) / 4)) return false;
  b = mp4Box(p, len, "stco", n);
  if (!b) {
    b = mp4Box(p, len, "co64", n);
    info.co64 = true;
  }
  if (!b || n < 8) return false;
  info.stco = b;
  info.chunkCount = readBe32(b + 4);
  if (info.chunkCount == 0 || info.chunkCount > (n - 8) / (info.co64 ? 8 : 4)) return false;

  b = mp4Box(p, len, "stsd", n);
  if (!b || n < 8 + 36) return false;
  const uint8_t* entry = b + 8;
  const size_t entrySize = min((size_t)readBe32(entry), n - 8);
  const uint32_t version = readBe16(entry + 16);  // QuickTime 形式は項目が増える
  const size_t children = 36 + (version == 1 ? 16 : version == 2 ? 36 : 0);
  if (entrySize <= children) return false;
  const uint8_t* c = entry + children;
  const size_t cLen = entrySize - children;
  const bool alac = memcmp(entry + 4, "alac", 4) == 0;
  if (!alac && memcmp(entry + 4, "mp4a", 4) != 0) return false;
  const char* name = alac ? "alac" : "esds";
  size_t boxLen = 0;
  const uint8_t* box = mp4Box(c, cLen, name, boxLen);
  if (!box) {
    size_t waveLen = 0;
    const uint8_t* wave = mp4Box(c, cLen, "wave", waveLen);
    if (wave) box = mp4Box(wave, waveLen, name, boxLen);
  }
  if (!box) return false;
  info.alac = alac;
  if (!alac) return m4aReadEsds(box, boxLen, info);
  if (boxLen < 28) return false;
  memcpy(info.alacCookie, box + 4, 24);
  return true;
}

// ファイル先頭（p から len バイト）の moov を読む。長さは info.durationMs に入れ、途中から再生できれば true
static bool m4aReadInfo(const uint8_t* p, size_t len, M4aInfo& info) {
  size_t moovLen = 0;
  const uint8_t* moov = mp4Box(p, len, "moov", moovLen, true);
  if (!moov) return false;
  // 最初の音声のトラックを探す
  size_t pos = 0;
  while (pos + 8 <= moovLen) {
    const size_t size = readBe32(moov + pos);
    if (size < 8) break;
    const size_t avail = min(size, moovLen - pos);
    if (memcmp(moov + pos + 4, "trak", 4) == 0) {
      size_t mdiaLen = 0, hdlrLen = 0, mdhdLen = 0, minfLen = 0, stblLen = 0;
      const uint8_t* mdia = mp4Box(moov + pos + 8, avail - 8, "mdia", mdiaLen, true);
      const uint8_t* hdlr = mdia ? mp4Box(mdia, mdiaLen, "hdlr", hdlrLen) : nullptr;
      if (hdlr && hdlrLen >= 12 && memcmp(hdlr + 8, "soun", 4) == 0) {
        const uint8_t* mdhd = mp4Box(mdia, mdiaLen, "mdhd", mdhdLen);
        if (!mdhd || mdhdLen < 20 || (mdhd[0] == 1 && mdhdLen < 32)) return false;
        const bool v1 = mdhd[0] == 1;
        info.timescale = readBe32(mdhd + (v1 ? 20 : 12));
        const uint64_t duration = v1 ? readBe64(mdhd + 24) : readBe32(mdhd + 16);
        if (!info.timescale) return false;
        info.durationMs = (uint32_t)(duration * 1000 / info.timescale);
        const uint8_t* minf = mp4Box(mdia, mdiaLen, "minf", minfLen, true);
        const uint8_t* stbl = minf ? mp4Box(minf, minfLen, "stbl", stblLen) : nullptr;
        if (!stbl) return false;
        info.table = (uint8_t*)heap_caps_malloc(stblLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!info.table) return false;
        memcpy(info.table, stbl, stblLen);
        return m4aReadTables(info.table, stblLen, info);
      }
    }
    if (size > moovLen - pos) break;
    pos += size;
  }
  return false;
}

static uint32_t m4aSampleSize(const M4aInfo& info, uint32_t sample) {
  return info.sampleSize ? info.sampleSize : readBe32(info.stsz + 12 + sample * 4);
}

static uint32_t m4aChunkOffset(const M4aInfo& info, uint32_t chunk) {
  return info.co64 ? readBe32(info.stco + 8 + chunk * 8 + 4) : readBe32(info.stco + 8 + chunk * 4);
}

// 指定した時刻のサンプルに合わせる。actualMs にそのサンプルの時刻を返す。表が合わなければ false
static bool m4aSeek(const M4aInfo& info, uint32_t ms, M4aCursor& c, uint32_t& actualMs) {
  const uint64_t target = (uint64_t)ms * info.timescale / 1000;
  uint64_t time = 0;
  uint32_t sample = 0;
  for (uint32_t i = 0; i < info.sttsCount; i++) {
    const uint32_t count = readBe32(info.stts + 8 + i * 8), delta = readBe32(info.stts + 12 + i * 8);
    if (delta && time + (uint64_t)count * delta > target) {
      const uint32_t n = (uint32_t)((target - time) / delta);
      sample += n;
      time += (uint64_t)n * delta;
      break;
    }
    sample += count;
    time += (uint64_t)count * delta;
  }
  if (sample >= info.sampleCount) return false;
  actualMs = (uint32_t)(time * 1000 / info.timescale);

  uint32_t first = 0;  // chunk の最初のサンプル番号
  uint32_t entry = 0;
  for (uint32_t chunk = 0; chunk < info.chunkCount; chunk++) {
    while (entry + 1 < info.stscCount && chunk + 1 >= readBe32(info.stsc + 8 + (entry + 1) * 12)) entry++;
    const uint32_t perChunk = readBe32(info.stsc + 12 + entry * 12);
    if (sample < first + perChunk) {
      uint32_t offset = m4aChunkOffset(info, chunk);
      for (uint32_t s = first; s < sample; s++) offset += m4aSampleSize(info, s);
      c = { sample, chunk, first, entry, offset };
      return true;
    }
    first += perChunk;
  }
  return false;
}

// 次のサンプルへ進む。最後まで来たら false
static bool m4aNext(const M4aInfo& info, M4aCursor& c) {
  if (c.sample + 1 >= info.sampleCount) return false;
  const uint32_t size = m4aSampleSize(info, c.sample);
  c.sample++;
  if (c.sample - c.chunkFirstSample < readBe32(info.stsc + 12 + c.stscEntry * 12)) {
    c.offset += size;
    return true;
  }
  if (++c.chunk >= info.chunkCount) return false;
  c.chunkFirstSample = c.sample;
  while (c.stscEntry + 1 < info.stscCount && c.chunk + 1 >= readBe32(info.stsc + 8 + (c.stscEntry + 1) * 12)) c.stscEntry++;
  c.offset = m4aChunkOffset(info, c.chunk);
  return true;
}

// AAC の1サンプルの前に付ける ADTS ヘッダー（7バイト。AAC-LC として扱い、HE-AAC はデコーダが判別する）
static void m4aAdtsHeader(const M4aInfo& info, uint32_t size, uint8_t* h) {
  const uint32_t total = size + 7;
  h[0] = 0xFF;
  h[1] = 0xF1;
  h[2] = (uint8_t)((1 << 6) | (info.aacRateIndex << 2) | (info.aacChannels >> 2));
  h[3] = (uint8_t)(((info.aacChannels & 3) << 6) | (total >> 11));
  h[4] = (uint8_t)(total >> 3);
  h[5] = (uint8_t)(((total & 7) << 5) | 0x1F);
  h[6] = 0xFC;
}

#endif  // SEEK_H
