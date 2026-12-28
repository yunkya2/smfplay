# SMFPLAY.X — X68000 SMF プレイヤー

Standard MIDI File (SMF) を、RCP 形式への変換なしに X68000 の MIDI ポート
(CZ-6BM1 互換ボード: 純正 MIDI ボード / PilederX / X68000 Z の MIDI ボード
エミュレーション) へ直接再生する Human68k 用プレイヤーです。
RCD などの常駐ドライバは不要です。

開発経緯と検証記録は [HISTORY.md](HISTORY.md) にまとめています。

## 使い方

```
SMFPLAY [options] file.mid
  -p1 / -p2   MIDIボード1 ($EAFA00、既定) / 2 ($EAFA10)
  -g          再生前に GS Reset を送信
  -m          再生前に GM Reset を送信
  -l          ループ再生
  -n          ボードを初期化しない (RCD 等の常駐ドライバが初期化済みの場合)
  -q          演奏パネルを省略し、従来の簡易表示で再生
  -d          デバッグ表示（パネルを無効化）
  -t          Timer-D を使わない (10ms タイミング)
```

再生中は ESC または Q で停止します。停止・終了時には全チャンネルへ
All Sound Off / All Notes Off / Reset All Controllers を送信します。

## 演奏パネル（既定で表示）

`SMFPLAY -g song.mid` で GS Reset 後にパネル付きで再生します。
`SMFPLAY -q -g song.mid` で同じ曲を簡易表示で再生できます。

- 画面を消去し、ファイル名、曲名（最初のトラック名）、経過時間と
  総時間（分・秒）、チャンネル 1〜16 を表示します。文字列は Shift_JIS
  を想定し、最大63バイト、制御文字は `?` に置換します。文字コード変換は行いません。
- Pgm は 0〜127。音色名は GM 基準の略称で、ch10 は Drums 固定です。
  MSB/LSB は CC0/32、Vol・Pan・Exp は CC7/10/11 の送信値です。
  初期値は順に 0/0、100、64、127。音源からの読み出しは行いません。
- Note と Vel は押鍵中の最新の音名（60 = C4）とベロシティです。
  Note Off と速度 0 の Note On で前の押鍵に戻り、CC120/123 で
  対象チャンネルの押鍵を消去します。ペダルによる残響は含みません。
  GS/GM Reset で全行を初期化します。リセットなしのループでは設定を引き継ぎます。
- 短い音は表示されない場合があり、イベントが密な区間では表示が遅れることがあります。

## 仕様

- SMF フォーマット 0 / 1 対応 (2 は非対応)。PPQ / SMPTE ディビジョン対応。
- テンポマップ (メタイベント 0x51) に従って再生。ランニングステータス、
  SysEx (F0/F7) 対応。
- タイミングは MFP Timer-D 割り込み 1kHz (IOCS _TIMERDST)。Timer-D が
  使用中 (CONFIG.SYS の PROCESS= 等) の場合は IOCS _ONTIME の 10ms 単位に
  フォールバックします。
- YM3802 はポーリング送信 (割り込み不使用)、31250bps / 8N1。
- ボードの有無は R54 (FIFO-Tx ステータス) の ready ビットで判定します。
- DOS _SUPER はネストできないため、プログラム全体をスーパーバイザモードで
  実行します。

## 注意

- 既定では YM3802 を初期化 します。RCD など MIDI ボードを使う
  常駐ドライバがいる環境では、そのドライバの状態を壊す可能性があります。
  その場合は `-n` を付けるか、常駐ドライバを外して使ってください。
- 2 ポート同時出力 (32 パート) には未対応です。`-p1` または `-p2` で出力先を選択します。

## ビルド

elf2x68k ツールチェインが必要です。XC ライブラリは使わず、newlib +
elf2x68k の libdos / libiocs (`<x68k/dos.h>` / `<x68k/iocs.h>`) で
ビルドします (`-specs=nano.specs` でサイズ削減)。

```
source ../env.sh
make            # SMFPLAY.X
make test       # パネル・パーサの合成テストと、既定パスにあれば XMAS88.MID の解析
make test TEST_MID=sample.mid  # 任意のファイルを追加で解析
```
