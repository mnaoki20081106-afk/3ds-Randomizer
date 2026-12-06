# 3ds-Randomizer

妖怪ウォッチ2 真打 (JP / TitleID `0004000000155100`) を、PC なしでランダマイザーとして遊ぶための CTRPluginFramework プラグイン（作成中）。

今は土台として「3gxを更新」（GitHub Releases からの自動更新）だけが入っています。

## 導入

1. [Releases](https://github.com/mnaoki20081106-afk/3ds-Randomizer/releases/latest) から `3ds-Randomizer.3gx` と `updater.bin` を取得
2. SD カードに置く（ファイル名は変えない）
   - `/luma/plugins/0004000000155100/3ds-Randomizer.3gx`
   - `/luma/plugins/0004000000155100/ext/updater.bin`
3. Rosalina メニューでプラグインローダーを有効にしてゲームを起動

以降はメニューの「設定 → 3gxを更新」から更新できます。

## 更新の仕組み

Snackworld.3gx と同じ方式です。

- 通信（curl / mbedTLS）は 3gx に入れず、外付けの `ext/updater.bin` を「3gxを更新」を押した時だけ読み込んで動かす（`tools/ext/updater/`）
- `releases/latest/download/latest.txt`（1行目=バージョン、2行目=SHA-256、3行目=サイズ）を取得し、今のバージョンと違うときだけ本体を落とす
- `data-manifest.txt`（置き場所・SHA-256・サイズ）に載っている追加データ（今は `ext/updater.bin`）も、無い・違うものだけ落とす
- `.new` に保存しながら SHA-256 を計算し、サイズとハッシュが一致したときだけ差し替える。差し替えは `.bak` 退避 → `.new` を本名に → `.bak` 削除。失敗したら `.bak` を戻す
- TLS は GitHub 用のルート証明書（`Includes/RootCAs.hpp`）で検証する。失敗したときだけ、確認のうえ検証なしで再試行する（その場合も SHA-256 は確認する）

## リリース手順

`VERSION` ファイルを新しいバージョン（例 `v0.1.1`）に書き換えて main に push するだけです。
`release.yml` がビルドして、そのバージョンのタグで Release を作り、`3ds-Randomizer.3gx`・`updater.bin`・`latest.txt`・`data-manifest.txt` を上げます。

## ビルド

GitHub Actions（`pablomk7/libctrpf:0.7.4`）でビルドします。ローカルでは devkitARM + libctrpf 0.7.4 + 3ds-mbedtls が必要です。

```sh
make VERSION=dev
sh tools/ext/updater/build.sh
```

## クレジット

- 更新の仕組み（`Sources/Updater.cpp`・`tools/ext/updater/`・`Includes/RootCAs.hpp`）は [Snackworld.3gx](https://github.com/mnaoki20081106-afk/Snackworld.3gx) から流用
- `Makefile`・`3gx.ld`・`lib/libcurl.a`・`Includes/curl/` は [salmarine469/ideaCTRPF](https://github.com/salmarine469/ideaCTRPF)（MIT License, Copyright (c) 2024 salmarine469）から流用
- libcurl: curl license（https://curl.se/docs/copyright.html）
- CTRPluginFramework
