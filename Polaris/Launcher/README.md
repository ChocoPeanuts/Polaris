# Polarisの配布・起動・更新

版の番号、フォルダー構成、起動、更新、ユーザーデータの正本。

## 版

`v<リリース>.<開発>.<小さな更新>`。開発番号が0の版は通常版、1以上の版は開発者版である（例: v0.0.0は通常版、v0.1.1は開発者版）。同じソースから両方を作れる。

- 普段のビルドの版は`CMakeLists.txt`の`project(Polaris VERSION …)`。配布物の版は`build_polaris.ps1 -Version`で指定する。
- 版を埋め込むのは`Output/version.cpp`とWindowsのバージョン情報だけで、計算コードは版に依存しない。
- 使用済みの番号（同名のZIPまたはGitのタグがあるもの）では配布物を作れない。
- 画面左上の版名、`result.txt`、出力した`state.json`に版を記録する。開発者版は`result.txt`の版に`(Developer)`が付く。

## フォルダー

アプリが使うフォルダーは`%LOCALAPPDATA%\Polaris`だけである。環境変数`POLARIS_HOME`（絶対パス）で変更できる。

```
Polaris.exe          入口
launch.json          モード、各種別の版
versions\v0.0.0\     通常版
versions\v0.2.2\     開発者版
  bin\                 polaris_desktop.exe、Qt・VCランタイムのDLL、platforms\ tls\（Qtのプラグイン）、data\
  LICENSES.txt         Polaris・Qt・同梱ライブラリーのライセンス
shared\              両方の版で共有するデータ
  settings.json        言語、テーマ、セーブデータの並び順など
  input.json           現在の入力、計算・出力・不確かさの設定
  slots\<ID>.json      セーブデータ（1件1ファイル）
  gsi\ geoid\ sil\     地形、ジオイド、ビルド済みSILプログラム
release\ dev\        各モードのパネル表示（window.json）
dev\                 デバッグ用諸元（debug_slot.json）、診断ログ（debug_log.txt）
```

## データの読み書き

- 版が知らない項目と選択肢は読み込まず、足りない項目は初期値にする。
- 保存時は直前のファイルを読み直し、その版が知らない項目を残して書く。知らない選択肢は、別の値を選ぶまで残す。
- セーブデータの上書きは、足りない項目を追加し、知らない項目を消さない。最後に保存した版をファイルに記録し、読込の確認画面に表示する。
- 変更のあったファイルだけを、一時ファイルからの置き換えで書く。
- 読めないファイルは`<名前>.unreadable-<日時>`へ退避し、その部分だけ初期値で起動する。`format`が新しいファイルは読まず、上書きもしない。
- 「入力内容」のキャッシュ削除は`input.json`ごと消すため、他の版の項目も消える。

## 起動

`Polaris.exe`は`launch.json`のモードの版を起動し、ウィンドウが開いたら終了する。別の場所へ移動・コピーしても、Polarisフォルダー内の`Polaris.exe`へ引き継ぐ。

- 更新後の初回起動に成功してから、同じ種別の前の版を消す。失敗したときは前の版へ戻す。起動中の版は消さない。
- `launch.json`がない、または壊れているときは、`versions`にある最も新しい版から作り直す。
- モードは設定画面の「開発者モード」で切り替える。もう一方の版がないときは操作できない。モードは再起動・更新後も維持する。

## 配布物

```powershell
./build_polaris.ps1 -Version v0.1.1
```

`../outputs/Polaris-v0.1.1-Windows-x64.zip`を作る（`-OutputDirectory`で変更可）。中身は`Polaris.exe`、`package.json`、`app\`。`app\`が版のフォルダーになる。動かすのに要るものだけを入れ、説明書類は入れない。`build_polaris.ps1`は版のフォルダーの中身が上の一覧と違えば配布物を作らない。`bin`の階層は、配置済みの`Polaris.exe`とv0.2.1までの更新機能が`bin\polaris_desktop.exe`を前提にするため残す。`package.json`（`polaris.package/1`）は版、起動プログラムの改訂番号、全ファイルのサイズとSHA-256を持つ。`Launcher/`を変更したときは`package.hpp`の`launcher_revision`を上げる。上げない限り、配置済みの`Polaris.exe`は置き換わらない。

初めて使うときはZIPを展開して`Polaris.exe`を開く。同じ方法で更新・追加もできる。配置後は展開したフォルダーを消してよい。

## 更新

設定画面の「ZIPから更新」で配布物のZIPを選ぶ。自動更新はしない。「更新を確認」はオンライン更新用で、対応するまで無効。

1. ZIPの`package.json`から版を読み、確認画面に現在の版と新しい版を出す。古い版も選べる。
2. `versions\.incoming-*`へ展開しながら全ファイルのサイズとSHA-256を確認する。不一致・中止・書込み失敗では何も変えない。
3. 版のフォルダーへ改名し、`launch.json`へ起動待ちとして記録する。次の起動から新しい版になる。

SHA-256は破損の検出だけを行い、作成者は確認しない。署名はオンライン更新と同時に導入する。
