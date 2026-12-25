# Polaris（開発者向け）

SPARK Platform for Integrated Computational Analysis

C++17 / Qt Widgetsによるロケットのシミュレーション・設計アプリケーション。使い方は[取扱説明書](Polaris_Manual.md)を参照する。

## 文書

|文書|内容|
|---|---|
|[取扱説明書](Polaris_Manual.md)|画面と操作、チュートリアル|
|[技術仕様書](Polaris_Technical_Specification.md)|計算の式、数値例、入力と出力の一覧|
|[実装仕様書](Simulation/README.md)|計算・保存・出力の動作の正本|
|[変更履歴](Simulation/HISTORY.md)|仕様の版ごとの変更と確認|
|[SILのコード接続](Simulation/SIL.md)|プログラム、配線、ライブラリ|
|[出力](Output/README.md)|TXT・CSV・PNG・KML・Blenderの定義|
|[設計](Design/README.md)|バロウマン、パラシュート|
|[配布・起動・更新](Launcher/README.md)|バージョン、フォルダー、インストール、配布物|

## 構成

|フォルダー|内容|
|---|---|
|`GUI`|画面、保存、履歴|
|`Simulation`|入力の解決、力学、積分、イベント、集合計算、SIL|
|`Output`|TXT・CSV・PNG・KML・Blenderの出力|
|`Design`|フィンの設計（バロウマン法）|
|`Launcher`|入口の`Polaris.exe`、インストール、更新|
|`Native`|コマンドライン、共有の資源（`Native/data`）|
|`ThirdParty`|同梱しているライブラリー|

- `Native/data/settings_schema.json`: 入力の型・上下限・単位・初期値・保存範囲の正本
- `Native/data/application_schema.json`: 画面の構成、出力の数量・列・軌道・プリセット
- `Native/data/jp.json`・`en.json`: 画面の表示の辞書
- `resource_directory()`は、実行ファイルの隣の`data`、ソースの`Native/data`の順に探す。環境変数`POLARIS_RESOURCE_PATH`で上書きできる。

## ビルド

Visual Studio 2022以降（C++によるデスクトップ開発、MSVC x64、Windows SDK）を使う。CMakeとQt 6.8.3は外側の`.native-build`に置く（`.native-build/deps/cmake`、`.native-build/qt`）。ビルド先は`.native-build/desktop`。

- 外側の`Polaris.slnx`か`Polaris.sln`を開き、x64を選んでF5で起動する。`Polaris.vcxproj`が`build_polaris.ps1`を通してCMakeを実行する。Debugは`RelWithDebInfo`（最適化とPDB）でビルドする。
- PowerShellでは`build_polaris.ps1`でビルドし、`launch_polaris.ps1`で起動する（`-Build`を付けるとビルドしてから起動）。
- CMakeを直接使う場合はこのフォルダーで次を実行する。コマンドラインだけなら`native-windows`を使う。

```
cmake --preset desktop-windows
cmake --build --preset desktop-windows
```

ReleaseのコードはO2・`/fp:strict`でコンパイルする。通常の起動、ビルド、計算にPythonとBlenderは要らない。SILのプログラムをコンパイルするときだけ、CMake 3.27以上とC++17のコンパイラーが要る。

## 配布物

外側のフォルダーで実行する。公開版は`-Kind release`、開発版は`-Kind dev`。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build_polaris.ps1 -Version v0.1.2 -Kind dev
```

`../outputs/Polaris-v0.1.2-Windows-x64.zip`ができる（`-OutputDirectory`で変更）。使った番号ではもう作れない。中身、番号の決め方、公開の手順は[配布・起動・更新](Launcher/README.md)を参照する。ライセンスの文は`CMakeLists.txt`が1つの`LICENSES.txt`にまとめる。

## 確認と一時ファイル

作業用のスクリプト、確認の入力と結果、控えは、`%LOCALAPPDATA%/Temp`の下の専用のフォルダーに置き、このリポジトリには加えない。変更時の決まりはリポジトリ直上の`AGENTS.md`に従う。

## 計算の限界

- 数値の比較は実際の飛行の精度を認証するものではない。[技術仕様書](Polaris_Technical_Specification.md)の第16章に範囲を示す。
- 実測との比較の決まりと、使える資料は[実測比較の節](Simulation/README.md#実測比較の基準と適用範囲の検討)にまとめる。
- バロウマンの大きい範囲の探索は近似で、最良であることを保証しない。
- 外部の3Dモデルは静的なメッシュだけを扱い、材質やテクスチャを完全には再現しない。

## 今後

- 遷音速のCNaと圧力中心の補正、造波抵抗
- 燃焼中のCdの入力欄
- 配布物のコード署名
- 実測との比較の追加（射角・風・時刻の記録が揃った資料から）
