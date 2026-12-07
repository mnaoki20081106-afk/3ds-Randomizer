# 3ds-Randomizer

妖怪ウォッチ2 真打 (JP / TitleID `0004000000155100`) を、PC なしでランダマイザーとして遊ぶための CTRPluginFramework プラグイン（作成中・実機での確認はこれから）。

PC 用の YKWrandomizer（日本語版 exe）の処理を 3gx に移したものです。ゲームの中でランダム化した `yw2_a.fa` を作り、Luma の LayeredFS の場所に置くので、ゲームを起動し直せばそのまま遊べます。

## 使い方

1. ゲームを起動し、プラグインのメニューで「ランダマイザー」を開く（設定済なら「設定して生成」を選ぶ）
   - 「ランダマイザー（未設定）／（設定済）」: 一度設定すると「設定済」になり、「今の設定で再生成」（設定画面を開かずに前回の設定で作る）も選べます
2. 元の exe と同じ 4 つのタブ（特性 (1) / 特性 (2) / 野生エリア / その他）で項目を選ぶ
   - L/R: タブ　↑↓: 項目　←→ か A: 値を変える（% は A で数字入力）　タッチでも操作できる
   - Y: シード（同じシード・同じ設定なら同じ結果）　X: おまかせ（全部ランダム / 全部戻す）
3. START で生成。初回は元の fa（約 900MB）を SD に写すので 15 分ほどかかります。SD の空きが 1GB ほど必要です
   - 2 回目からは、SD の fa に変わるファイルだけを書き込むので短時間で終わります（元の中身はいつもゲームの RomFS から読みます）
   - 途中で失敗しても作業用の fa（`yw2_a.fa.tmp`）は残るので、次の生成は差分で済みます
4. 終わったら「再起動しますか？」で「はい」→ HOME メニューからゲームを起動し直す

- 作られるファイル: `/luma/titles/0004000000155100/romfs/yw2_a.fa` だけ（更新データの中身も入れてあります。Luma は本体・更新データの両方をこのフォルダから読みます。Luma の設定「Enable game patching」を ON にしてください）
- ランダム化の内容は `/luma/plugins/0004000000155100/random_log.txt`、設定は同じ場所の `settings.txt`
- Luma の設定で「Enable game patching」を有効にしておく必要があります
- 元に戻すときはメニューの「生成した fa を消す（元に戻す）」
- ランダマイザーは新しく始める冒険で遊ぶ前提です。既存のセーブデータの管理は自分でしてください

## ランダム化の結果を検索（ネタバレ注意）

「ランダム化の結果を検索」で、SD の fa の表を読み、妖怪を条件で探せます。**結果を見ると、何が出てくるか分からない楽しさなど、ゲームの面白さを損ねる可能性があります**（最初に確かめます）。

- 条件: 種族・ランク（E〜S）・レアリティ（ノーマル・レア・レジェンド）・スキル・こうげき・妖術・とりつき・ひっさつ。どれも一覧から選びます（今の条件で当てはまる妖怪がいるものだけ、体数つきで出ます）
- 結果を選ぶと、ステータス・技・スキル・ドロップ・進化・合体を表示
- 技・スキルは random_log.txt と同じ英語名（元の exe の名前表）。種族・ランクは日本語
- 検索は `search_index.txt`（3gx と同じ場所、1 体 1 行）を 1 行ずつ読むので、fa を開かず少ないメモリで動きます。生成の時に一緒に作ります。
- 無い時・今のランダム化と合わない時（前の版やほかのランダマイザーで作った fa など）は、初めて検索した時に今の fa から作ります（初回だけ時間がかかります）。
- 「ランダム化を保存」「戻す」で `saves/slotN_index.txt` として一緒に保存・復元します。

## 日本語入力

CTRPF の文字入力（保存の名前、Action Replay のコードの名前・メモなど）は、日本語キーボードになります（`Sources/jpkb/`）。

- 50 音のかな・カナ・英数・記号（SELECT か下の段で切り替え）。かなを打つと上の欄に変換の候補が出て、タッチで決まります。↓ で候補の一覧
- 選んだ候補は覚えて、次から先に出します（印付き。長押しで消せる。`jp-learn.txt`）
- 決めた直後の「消す」で、決める前のかなに戻ります。かなを長押しすると ゛ ゜ 小さい字を選べます
- ボタン: 十字キー + A でキー、B でやめる、X で 1 文字消す、Y で全部消す、L/R でカーソル、START で説明
- 変換辞書は `kanji-list.txt`（3gx と同じ場所）。「3gxの更新」で一緒に入ります。Mozc のオープンソース辞書から `dict/mkdict.py` で作っています（ライセンスは `THIRD_PARTY_mozc_dictionary_LICENSE`）
- 元は Snackworld.3gx の日本語キーボード（`ctrpf/source/JpKeyboard.cpp`・`JpIme.cpp`）。CTRPF の `KeyboardImpl.cpp`（0.7.4）を同梱し、文字入力だけを差し替えています

## ランダム化の保存・リストア（メニューの「ランダム化保存」フォルダ）

- 「ランダム化を保存」: 今の fa のランダム化を、スロット 1〜10 のどれかに名前を付けて保存します（名前は日本語も可、24 文字まで。空でも可）。ゲームの元の fa（RomFS・更新データ）と比べて、違う所だけを `/luma/plugins/0004000000155100/saves/slotN.sav` に書きます。ランダム化の内容（random_log.txt）も `slotN_log.txt` に写します。
- 「保存したランダム化に戻す」: SD の fa を、保存した時のランダム化に戻します。fa の書き直しはしません（ランダム化が書き換えるファイルだけを元に戻してから、保存した中身を書きます）。
- 「保存したランダム化の管理」: スロットの名前を変える・詳しく見る（日時・シード・保存した版・更新データの有り無し）・消す ができます。
- 戻すには、SD に一度生成した fa があることと、更新データの有り無しが保存した時と同じであることが必要です。
- 保存ファイルには CRC を付けています。途中で切れたり壊れたりした保存ファイルは、fa に何も書かずに断ります（v0.2.28 で作った CRC の無い保存も読めます）。

## 元の exe との違い

- シードを指定できる（元の exe は毎回ばらばら）
- 基本ステータスに「ランダム(ランク準拠)」を追加。強さの合計はランクで決まり、配分だけがランダム（上のランクほど必ず強い。進化・合体の後もランクどおりなので、進化前より弱くなることもある）
- 元の exe で効いていなかった次の 2 点を直しています
  - 野生・固定妖怪の「レベル補正(%)」が計算だけされて書き込まれていなかった
  - 「経験値を調整」が「お金を調整」のチェックを見ていた
- 真打に無い項目（待ち時間・もらえる妖怪・妖怪コミュニティなど）は出していません

## 導入

1. [Releases](https://github.com/mnaoki20081106-afk/3ds-Randomizer/releases/latest) から `3ds-Randomizer.3gx` と `updater.bin` を取得
2. SD カードに置く（ファイル名は変えない）
   - `/luma/plugins/0004000000155100/3ds-Randomizer.3gx`
   - `/luma/plugins/0004000000155100/ext/updater.bin`
3. Rosalina メニューでプラグインローダーを有効にしてゲームを起動

以降はメニューの「CTRPF設定 → 3gxの更新」から更新できます。

## 更新の仕組み

Snackworld.3gx と同じ方式です。

- 通信（curl / mbedTLS）は 3gx に入れず、外付けの `ext/updater.bin` を「3gxの更新」を押した時だけ読み込んで動かす（`tools/ext/updater/`）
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

## テスト（PC）

`make -C tests` で、偽の fa（本体・更新データ）を作ってランダム化・書き出し・読み直しまでを確かめます（g++ と python3 が必要）。

## クレジット

- ランダム化の処理は YKWrandomizer（Tiniifan）と、その日本語版の exe を元にしています
- 画面の描画（`Sources/ui/`）と CTRPF の内部ヘッダー（`ctrpf/include/`）は Snackworld.3gx から流用
- 更新の仕組み（`Sources/Updater.cpp`・`tools/ext/updater/`・`Includes/RootCAs.hpp`）は [Snackworld.3gx](https://github.com/mnaoki20081106-afk/Snackworld.3gx) から流用
- `Makefile`・`3gx.ld`・`lib/libcurl.a`・`Includes/curl/` は [salmarine469/ideaCTRPF](https://github.com/salmarine469/ideaCTRPF)（MIT License, Copyright (c) 2024 salmarine469）から流用
- libcurl: curl license（https://curl.se/docs/copyright.html）
- CTRPluginFramework
