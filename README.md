# Polaris

SPARK Platform for Integrated Computational Analysis

ロケットの飛行シミュレーションと設計支援を行うWindowsアプリケーションです。C++17とQt 6で書かれています。

> 開発中です。ベースが完成するまでは開発版（pre-release）だけを公開します。計算結果は検証の範囲内でのみ使ってください（[実装仕様書](Polaris/Simulation/README.md)）。

## できること

- 6自由度の飛行計算（ランチャー、推力、空力、気象、パラシュート回収、ペイロードの分離）
- 機体の寸法からの空力係数の計算
- Single / Grid / Monte Carlo の計算、落下分散と感度の解析、落下区域の内外の判定
- Barrowman法によるフィンの設計、パラシュートの設計
- 実機用Arduinoスケッチを動かすSIL（TVC・フィンの制御を含む）
- 結果のグラフ、CSV、Blenderによるアニメーション

## インストール

動作環境: Windows 10 / 11（64ビット）。管理者の権限は要りません。

1. [Releases](https://github.com/ChocoPeanuts/Polaris/releases) から`Polaris.exe`をダウンロードします（`Polaris-<バージョン>-Windows-x64.zip`の中にも入っています）。
2. `Polaris.exe`を開き、保存先を確かめて「インストール」を押します。初期の保存先は`%LOCALAPPDATA%\Polaris`で、バージョンはGitHubから入ります。
3. 以後はスタートメニューの「Polaris」から開きます。

署名のないプログラムのため、初回にWindowsの警告が出ることがあります。その場合は「詳細情報」→「実行」で開けます。

バージョンの切り替え、更新、削除は設定画面の「アップデート」で行います。アンインストールは「設定 → アプリ」から行います。詳しくは[配布・インストール・起動・更新](Polaris/Launcher/README.md)を参照してください。

## ソースからのビルド

Visual Studio（C++によるデスクトップ開発）で`Polaris.sln`を開き、Release・x64でビルドします。くわしい手順と配布物の作り方は[Polaris/README.md](Polaris/README.md)を参照してください。

## 文書

- [取扱説明書](Polaris/Polaris_Manual.md)（[PDF](Polaris_Manual.pdf)）: 初めて使うときはここから
- [技術仕様書](Polaris/Polaris_Technical_Specification.md)（[PDF](Polaris_Technical_Specification.pdf)）: 計算の式と入出力の一覧
- [実装仕様書](Polaris/Simulation/README.md)、[変更履歴](Polaris/Simulation/HISTORY.md)
- [SILのコード接続](Polaris/Simulation/SIL.md)
- [設計（Barrowman最適化）](Polaris/Design/README.md)

## ライセンス

Polarisは[MIT License](LICENSE)で公開しています。

同梱しているライブラリー（Qtなど）のライセンスは、各バージョンのフォルダーの`LICENSES.txt`と`Polaris/ThirdParty`にあります。
