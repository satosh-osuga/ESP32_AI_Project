# 再生テスト用の音声ファイル変換

1曲の音声ファイルから、Project7 の再生確認に使う各形式のファイルを作る。元のファイルは変更しない。

## 準備（最初の1回）

Python 3 が必要。このフォルダで PowerShell を開き、次を実行する。

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
```

## 使い方

```powershell
# すべての形式を作る（元のファイルと同じ場所の converted フォルダへ）
.\.venv\Scripts\python.exe convert_audio.py "D:\Music\song.flac"

# 形式と出力先を指定する
.\.venv\Scripts\python.exe convert_audio.py "D:\Music\song.flac" -f flac24-96 m4a-alac -o D:\Music\test
```

| 形式名 | 出力 |
|---|---|
| `flac16-44` | FLAC 16 bit / 44.1 kHz |
| `flac24-44` | FLAC 24 bit / 44.1 kHz |
| `flac24-48` | FLAC 24 bit / 48 kHz |
| `flac24-96` | FLAC 24 bit / 96 kHz |
| `aac` | AAC（ADTS）256 kbps / 44.1 kHz |
| `m4a-aac` | M4A（AAC）256 kbps / 44.1 kHz |
| `m4a-alac` | M4A（ALAC）24 bit / 44.1 kHz |

- 同じ名前のファイルがある場合は、作り直さない。
- 元の音源より高いサンプリング周波数やビット数に変換しても、音質は上がらない。動作確認用。
- 曲名などのタグは引き継がない。
- 市販の音源を変換したファイルは、このリポジトリに含めないこと。
