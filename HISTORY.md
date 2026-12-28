# SMFPLAY.X の開発経緯と検証記録

利用方法は [README.md](README.md) を参照してください。

## 構成

- `smf.c` / `smf.h` — SMF パーサ (C99、stdint.h 使用)
- `ym3802.c` / `ym3802.h` — CZ-6BM1 (YM3802) 送信レイヤ
- `main.c` — プレイヤー本体 (スケジューリング、キー入力)
- `test_smf.c` — ホスト側テスト

参考: 『Outside X68000』MIDI ボードの章、MAME ym3802 デバイス、
px68k midi.c。

## 検証状況 (2026-12-28)

- パーサ: ホスト側テスト (合成ケース + XMAS88.MID: フォーマット0、
  480PPQ、1674イベント、52.9秒、先頭 GS Reset) 合格。
- ix68k (Human68k 3.02、MIDI ボード無し): 起動・SMF 解析・
  「no MIDI board」検出まで確認。なお XC specs ビルドはこの環境で
  起動時に固まったため、既定 (newlib) specs でビルドしています。
- X68000 Z XVI (MIDI ボードエミュレーション) + Roland SC-88 で
  XMAS88.MID の再生を確認 (Timer-D 経路・_ONTIME 経路とも、
  newlib + libdos/libiocs 版でも確認)。
  PilederX + 実機での発音は未検証です。
