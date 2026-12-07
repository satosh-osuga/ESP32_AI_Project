# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
"""再生テスト用の音声ファイルを作る。

1曲の音声ファイル（FLAC など）から、指定した形式のファイルを作る。元のファイルは変更しない。
使い方は同じフォルダの README.md を参照。
"""
import argparse
import sys
from pathlib import Path

try:
    import av
    import soundfile as sf
    import soxr
except ImportError as e:
    sys.exit(f'ライブラリがありません: {e.name}（README.md の準備を行ってください）')


def make_flac(src, dst, rate, bits):
    data, src_rate = sf.read(src, dtype='float64', always_2d=True)
    if rate != src_rate:
        data = soxr.resample(data, src_rate, rate, quality='VHQ')
    limit = 1.0 - 2.0 ** -(bits - 1)
    sf.write(dst, data.clip(-1.0, limit), rate, format='FLAC', subtype=f'PCM_{bits}')


def encode(src, dst, rate, codec, sample_format, container, bit_rate=None):
    # M4A は、曲の情報（moov）を先頭に置く。後ろにあると、プレーヤーで再生できない
    options = {'movflags': '+faststart'} if container == 'ipod' else {}
    with av.open(str(src)) as inp, av.open(str(dst), 'w', format=container, options=options) as out:
        stream = out.add_stream(codec, rate=rate)
        stream.format = sample_format
        stream.layout = 'stereo'
        if bit_rate:
            stream.bit_rate = bit_rate
        resampler = av.AudioResampler(format=sample_format, layout='stereo', rate=rate)
        for frame in inp.decode(audio=0):
            for f in resampler.resample(frame):
                out.mux(stream.encode(f))
        for f in resampler.resample(None):
            out.mux(stream.encode(f))
        out.mux(stream.encode(None))


# 形式名 → (出力ファイル名の末尾, 作り方)
FORMATS = {
    'flac16-44': ('_16bit_44.1kHz.flac', lambda s, d: make_flac(s, d, 44100, 16)),
    'flac24-44': ('_24bit_44.1kHz.flac', lambda s, d: make_flac(s, d, 44100, 24)),
    'flac24-48': ('_24bit_48kHz.flac', lambda s, d: make_flac(s, d, 48000, 24)),
    'flac24-96': ('_24bit_96kHz.flac', lambda s, d: make_flac(s, d, 96000, 24)),
    'aac': ('_AAC.aac', lambda s, d: encode(s, d, 44100, 'aac', 'fltp', 'adts', 256000)),
    'm4a-aac': ('_AAC.m4a', lambda s, d: encode(s, d, 44100, 'aac', 'fltp', 'ipod', 256000)),
    # ALAC の 24bit は、32bit の形式（s32p）を指定して作る
    'm4a-alac': ('_ALAC24.m4a', lambda s, d: encode(s, d, 44100, 'alac', 's32p', 'ipod')),
}


def main():
    parser = argparse.ArgumentParser(description='再生テスト用の音声ファイルを作る')
    parser.add_argument('source', type=Path, help='元の音声ファイル（FLAC、WAV など）')
    parser.add_argument('-o', '--output', type=Path, help='出力先のフォルダ（省略時は、元のファイルと同じ場所の converted）')
    parser.add_argument('-f', '--format', nargs='+', choices=sorted(FORMATS), default=list(FORMATS),
                        help='作る形式（省略時はすべて）')
    args = parser.parse_args()

    if not args.source.is_file():
        sys.exit(f'ファイルがありません: {args.source}')
    folder = args.output or args.source.parent / 'converted'
    folder.mkdir(parents=True, exist_ok=True)

    for name in args.format:
        suffix, make = FORMATS[name]
        dst = folder / (args.source.stem + suffix)
        if dst.exists():
            print(f'{name}: すでにあるので作りません: {dst}')
            continue
        make(args.source, dst)
        print(f'{name}: {dst.stat().st_size:,} bytes  {dst}')


if __name__ == '__main__':
    main()
