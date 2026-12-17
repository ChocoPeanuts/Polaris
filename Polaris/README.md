# Polaris

SPARK Platform for Integrated Computational Analysis

C++17 / Qt Widgetsによるロケットのシミュレーション・設計アプリケーション。

## ペイロード

ペイロードページ内の「構造・空力・推進・パラシュート」4タブで、機体と同じ物理モデルの
単体諸元を入力する。ペイロードがオフでも編集でき、スクロールはページ全体で行う。
機体・ペイロードの推進欄は推力モデル・酸化剤・燃料へ分け、質量・位置・形状を成分ごとにまとめる。
単体重心はペイロードの前端/後端基準を切り替えられ、搭載位置は
機体に対するペイロード後端位置を指定する。搭載時の全体重心・慣性は自動合成する。
分離後は推力と姿勢を計算する。点火条件は「分離後の遅延時間」のみで、0秒は即時点火。
搭載中の燃焼は行わず、未分離なら点火しない。ペイロードのパラシュートは1段。
「機体」の質量・重心・慣性・空力は、ペイロードとフェアリングを含む全機の値を入力する。分離後の機体の値は引き算で自動計算する。ペイロードの追加設定は画面から外し、通常回収を使う。
搭載時重心の入力欄は撤去し、GUIは単体諸元へ統一する。旧設定に不足する単体諸元は入力して補う。
位置・姿勢・質量・推力等はCSVとカスタム出力へ保存できる。
この版は機体と1個のペイロードを扱い、任意段数・偏心/傾斜搭載・再接続には対応しない。
詳細と検証範囲は [実装仕様書](Simulation/README.md) のペイロード節を参照する。

## 配布版の起動

Windows x64用のPolaris-x.y.z-Windows-x64.exeを起動する。この単体EXEだけを別PCへコピーできる。
Qt6Network.dllを含むQt・プラグイン・Visual C++ランタイム・data・ライセンスをEXEへ同梱する。
初回は%LOCALAPPDATA%/Polaris/runtime/版番号-内容ハッシュへ配置し、次回以降は再利用する。
同梱ファイルの欠損やサイズ・更新日時の変化を検出したらSHA-256を確認し、必要なファイルだけ修復する。
通常のシミュレーションにはVisual Studio、Python、Blenderのインストールは不要。起動に管理者権限は要求しない。
SILのコードをコンパイルする場合はCMake 3.27以上とC++17コンパイラーが別途必要。
WindowsではVisual StudioのC++開発ツール（Build Toolsも可）とWindows SDKを用意し、CMakeをPATHから実行できるようにする。
操作・接続方法は[SILのコード接続](Simulation/SIL.md)を参照する。
フォルダー版のbin/polaris_desktop.exeはDLL等と一緒に使う内部実行ファイル。ZIPが必要な場合のみ作成時に-CreateZipを指定する。
ユーザー設定は通常どおりユーザープロファイル内のPolaris/cacheへ保存する。
この配布物はユーザー別のランタイムキャッシュを使うポータブル版。インストーラーとコード署名は含まない。

## 起動・ビルド

Visual Studio Communityでは外側のPolaris.slnxまたはPolaris.slnを開き、
Debug/Release・x64を選んでF5で起動する。C++によるデスクトップ開発、
MSVC x64/x86ツール、Windows SDKが必要。外側の.vsconfigに構成を記録する。
専用のPolaris.vcxprojからbuild_polaris.ps1経由でCMakeを実行する。
Debug/F5はRelWithDebInfo（最適化＋PDB）、ReleaseはReleaseへ渡す。
F5では_NO_DEBUG_HEAP=1を設定する。最適化付きデバッグでは変数表示やステップ実行に制限がある。

外側のlaunch_polaris.ps1で起動し、-Buildを指定した場合だけ開発用ビルドを行う。
ビルドのみ実行する場合はbuild_polaris.ps1を使う。配布物の作成は最終準備時に行う。

ソースフォルダでCMakeを直接使う場合:

    cmake --preset desktop-windows
    cmake --build --preset desktop-windows

この環境のCMakeは../.native-build/deps/cmake/data/bin/cmake.exe、
Qt 6.8.3は../.native-build/qt。ビルド先は../.native-build/desktop。
CLIだけをビルドする場合はnative-windowsを使う。
検証専用ターゲット・自己確認モード・固定テストデータは撤去した。
通常の起動・ビルドでテストを生成・実行しない。

## 実装と定義

体系的な技術説明・入力/出力一覧は [Polaris技術仕様書](Polaris_Technical_Specification.md) を参照する。

- [実装仕様・座標・単位・積分・イベント](Simulation/README.md)
- [出力・カスタムPNG/CSV/TXT](Output/README.md)
- [バロウマン・パラシュート設計](Design/README.md)

実装はGUI・Simulation・Output・Designに分ける。NativeにはCLIと共有資源を置く。
Native/data/settings_schema.jsonが入力の型・上下限・単位・初期値・保存範囲の正本。
Native/data/application_schema.jsonに画面構成と出力の数量・列・軌道・プリセットをまとめる。
プリセット表はoutput.mode_preset_filesの一か所で管理する。
Native/data/jp.json・en.jsonは日本語・英語の表示辞書。設定の言語選択は「日本語」「English」と各言語名で表示する。変更を確定して再起動すると反映され、キャンセル・再起動失敗では元の選択へ戻る。WMM.COF、ジオイド格子、アニメーション用.blendは実行資源。
Python環境やBlenderの別プロセスは使用しない。

resource_directory()はプロセス内で共有する。移動先の実行ファイルに隣接するdata、
開発用ソース内のNative/dataを解決し、POLARIS_RESOURCE_PATHでも上書きできる。
CLIはrun/verify、resolve-state/run-state/verify-state、import-state、registryを備える。
入力ファイルへの相対パスは保存条件のあるフォルダを基準に解決する。

## 一時ファイルと検証

今後の作業用スクリプト、検証入力・結果・ログ、退避コピーは、プロジェクト外の
Windows一時フォルダにPolaris-work等の専用フォルダを作って保存する。
通常のWindows環境では%LOCALAPPDATA%/Tempを使用できる。
作業領域に日付付きの検証・バックアップフォルダやZIPを増やさない。
必要な検証だけを選び、終了したら不要な一時ファイルを片付ける。
本来の入力、保存条件、ユーザーキャッシュ、既存結果、依存ライブラリを検証用と誤認して削除しない。
アプリが行うキャッシュ破損時の復旧用コピーはユーザーデータの保護機能として維持する。

アプリ実行時の出力はメモリ内で生成してから最終ファイルへ保存し、出力用の一時ファイルは作らない。
設定キャッシュは内容が変わったときだけ保存する。置換前の内容をメモリに保持して通常の書込失敗時に
復元を試みるが、一時ファイルによる置換を使わないため、停電やプロセス強制終了に対する原子的保存ではない。
入力CSVは32MiB・16ファイル、GUI地図画像は50MiBを上限にメモリで共有する。
GUI地図画像はアプリ終了で破棄する。標高タイルと保存条件の永続キャッシュは保持する。

## 計算・出力の限界

数値比較は実飛行精度の認証ではない。入力・近似・取得範囲は実装仕様に従う。
大きいバロウマン探索は決定的な近似探索であり、大域最適性を保証しない。
C++から.blendを直接出力する。GLB出力や内蔵3Dビューアは備えない。
外部モデルは静的メッシュと階層変換を扱うが、材質・テクスチャ・曲線・モディファイアを完全には再現しない。
全形式・全モデル、全ネットワーク経路の実ファイル検証は完了していない。
出力時の書込失敗を検出する。途中で失敗した結果フォルダには、それまでの成果物が残る場合がある。
旧版のすべての表示との同等性は保証しない。Releaseの配置・起動確認の範囲は次節に記載する。

過去の検証成果物・退避資料は2026-10-17の整理で削除した。
現行仕様の正本は上記の実装仕様書とソースコードとする。

## リリース準備と運用

現行の入力状態契約は2.3、出力契約は3.87。以下のリリース判定は2026-10-26時点の記録であり、
その後のSIL追加・修正の検証範囲は[実装仕様書の変更履歴](Simulation/README.md)を参照する。

Monte Carloは最大10000件・一様分布を維持する。中断再開機能は撤去し、通常の選択出力だけを保存する。
着地図・CSV・KMLは有効標本の95%領域へ統一し、計算完了率と性能評価を区別する。
性能閾値は撤去した。「モンテカルロ設定」は全17幅の新規既定値を0とし、12項目で%/実単位を切り替える。
第1/第2のCdS・開傘時刻偏差・開傘時間を設定する。角度と開傘時刻偏差はdeg/s固定。
回収・段・固定シードが無効でも幅・単位・シードを編集して保持でき、有効時だけ計算に使用する。
時刻偏差は該当段の通常制御だけに適用する。要求範囲プレビューと各群上部の説明文は削除した。
履歴の実単位は全節点への一定偏差で、物理制限による要求/実効範囲は結果へ記録する。
通常の停止操作は維持する。Gridは最大1000件。詳細は[実装仕様書](Simulation/README.md)を参照する。

現在のソースを基準にリリース前の検証を行う。旧版の合格結果を現行版の保証へ流用しない。
変更と検証の詳細は[実装仕様書の変更履歴](Simulation/README.md)へ集約する。
配布物の生成・公開は別工程とし、既存配布物を今回の検証済み版として扱わない。
別PC・クリーンVM・全ネットワーク経路・実飛行精度とコード署名は別途確認が必要である。

アプリのバージョンの正本はCMakeLists.txtのproject(VERSION)。画面、保存条件、HTTP識別子、
CLIの--version、Windows実行ファイルのFileVersion/ProductVersionへ同じ値を渡す。
入力schema、出力契約、設計結果schemaの番号は別の契約であり、アプリ版と混同しない。

通常ビルドは配布物やテストを作成しない。明示的なCMake installでだけ、外部の指定先へ
bin（実行ファイル・data）、plugins、Qtランタイム、ライセンス表示を配置する。
詳細な格納形式・キャッシュ・修復は[配布の仕様](Bundle/README.md)を参照する。

外側のPolarisフォルダーでPowerShellから再作成する手順（保存先は未使用の場所を指定）:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build_polaris.ps1 -Configuration Release -Package
```

保存先はCMakeの版番号から自動でoutputs/Polaris-x.y.z-Windows-x64とする。変更する場合は-PackageDirectoryを指定する。
指定先フォルダー・同名ZIP・同名EXEのいずれかが存在すると停止する。再作成時は未使用名を指定する。
GUI/CLIと配布用起動部のビルド、必要DLL・data・ライセンスの配置・確認、単体EXE化を行う。ZIPは-CreateZip指定時だけ作る。
通常の配布にはフォルダーと並ぶ同名.exeを使う。ZIPは従来のフォルダー版として利用できる。
Visual Studioで通常のビルド/F5を使う場合は従来どおりで、配布ZIPは自動生成しない。

Windowsのアイコンは元PNGの透明余白を除いたPolaris_icon.icoを使う。
16/20/24/32/40/48/64/128/256pxの絵柄を約96%の表示域に収め、QtとEXEで共有する。
タスクバーのボタン寸法はWindowsが管理するため、アイコン側の余白を最小限にする。
GUIのEXEはWindowsサブシステムで起動し、コンソールを同時表示しない。

    cmake --install ../.native-build/desktop --config Release --prefix <作業領域外の確認先>

2026-10-17に、日本語・空白を含む一時配置とSystem32/WindowsだけのPATHで、実GUIの起動・
正常終了、CLI計算、DLLの読込元と隣接dataを確認した。別PCやクリーンWindows VMの確認ではない。
配布はQt翻訳を要求しない構成とし、アプリ自身の表示はNative/data/jp.json・en.jsonを使う。選択辞書のみを起動時に読み込み、画面間で共有する。EnglishではQtの日本語翻訳を適用せず、カレンダー・アプリのファイルダイアログも英語にする。通常の生成レポート・グラフは英語とする。
Assimp、nlohmann/json、Zstandard、zlib、Qt、数値法、設計モデル、EGM96のNOTICEまたはライセンス情報を
CMake installへ登録した。Qtは使用SDKのQtBase SPDX SBOMを同梱する。アプリ自身のstderrは空。

GUIの寸法・余白・スタイルは、2026-10-18に表示倍率対応の変更前の換算へ戻した。
サイドバー・クイック実行パネル・操作部品の比率、主画面とカスタム設定のサイズ指定を復元し、
2026-10-17に追加した全体スクロールと大きい最小内容サイズの固定を取り消した。
既存の入力と計算モデルは変更しない。
左の保存一覧は横幅不足で自動収納し、☰から中央に重ねて一時表示できる。
手動の開閉指定を維持し、設定名の検索で一覧を絞り込める。
設定のUndo/Redoは対象ページへ移動し、対象入力欄をスクロール表示する。
Qtの仕様: https://doc.qt.io/qt-6.8/highdpi.html
配布API: https://doc.qt.io/qt-6.8/qt-generate-deploy-app-script.html

性能は起動（ウィンドウ構築）、ページ初回表示、テーマ変更、飛行計算、バロウマン、
選択ファイル出力を分ける。外部の固定入力・出力選択と同じPC・ビルド構成で3回の中央値を比較し、
増加が20%または5msの大きい方を超えたら退行として調べる。基準値を自動更新しない。
今回の外部確認先: %LOCALAPPDATA%/Temp/Polaris-release-review-20261017
review.cpp/CMakeLists.txtが明示実行用の測定、compare_performance.cjsが比較を受け持つ。
通常ビルドにはこれらを組み込まない。固定入力、ハッシュ、比較結果は同じ外部フォルダーに残す。

## 実測比較の現状

時刻・単位・高度基準・来歴の比較規則と、適用範囲の検討結果は
[実装仕様の実測比較節](Simulation/README.md#実測比較の基準と適用範囲の検討)にまとめる。
2024年Cチームは当日の射角・風・点火同期が不明のままで、既存21条件の感度比較として扱う。
追加したNDRTの2条件は上昇高度の予備比較であり、ピーク差の小ささだけで適合と判定しない。
ZIP全体の飛行比較は未完了。入力項目・物理式・保存形式は変更していない。
詳細な来歴、元資料のSHA-256、入力対応、比較CSVと対象別の確認範囲は、作業領域外の
%LOCALAPPDATA%/Temp/Polaris-release-review-20261017/provenance-followup に保持する。

## 今後のToDo

- [x] 現行入力だけで扱える範囲と、追加測定・新しい入力が必要な範囲を区分する。仕様書に検討表を記録済み。適用範囲の拡張実装・精度保証は未実施。
- [ ] 実測比較を継続する。時刻同期と測定量の定義が確認できた資料から、入力の不確かさ、モデル差、数値誤差を分けて評価する。射角・時刻・Cdを合わせ込んだ結果を独立検証と扱わない。
- [ ] 不具合報告補助をデバッグモードに統合する。既存ログを再利用し、利用者が対象・内容を確認して保存する。仕様書に対象情報と受入条件を記録済み。新しい常時ログや自動送信は追加しない。
- [ ] **検討: バロウマンのシミュレーション側への統合。** 「機体」に形状（ノーズ・胴体・フィン・ペイロード・フェアリング）を入力し、CNa・CP・減衰係数・分離後の1段目の空力をPolaris本体が形状から計算する。現在は「補助 → バロウマン」の結果を「機体」へ反映し、分離後は引き算で求める（仕様1.345）。実装前に決めること: 形状と係数の両方を入力した場合の優先順位（CFDや風洞のファイルを使う場合を残す）、`bw.*`の形状入力の移し先と設計・最適化機能との分担、Cdの扱い（現在のバロウマンはCdを計算しない）、既存の保存条件の変換。
- [ ] **保留: 結果比較UI。** 機能の詳細検討が終わるまで実装しない。実測比較のための外部CSV集計とは区別する。

以後は未確定条件の解消、比較資料の追加、残差の原因分離を先に行う。
物理モデルの変更と結果比較UIの実装は、それぞれ別途方針を決めてから着手する。

## 配布EXEの再作成（コマンドプロンプト / Visual Studio Community）

外側のPolarisフォルダー（Polaris.slnx、Polaris.sln、build_polaris.ps1がある場所）で、コマンドプロンプトから実行する。
PowerShell 5.1、CMake/Qt SDK（.native-build内）、Visual StudioのC++ワークロードを使う。

```bat
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "build_polaris.ps1" -Configuration Release -Package
```

出力名はCMakeLists.txtのproject(Polaris VERSION ...)から自動生成し、自作シミュレーター直下のoutputsへ保存する。
例えばCMakeの版番号が3.2.1ならPolaris-3.2.1-Windows-x64となる。バージョン更新時にコマンドを書き換える必要はない。
通常のBuild・F5は配布物を生成せず、-Packageを指定した場合だけEXE化する。
同名の成果物は上書きしない。再作成時に別名が必要なら-PackageDirectoryで出力先を明示する。
単体EXEと全依存ファイル入りフォルダーを同じソースから作成する。-CreateZipを追加した場合のみZIPも作成する。
配布する単体ファイル名もCMakeの版番号に従う（上記の例では..\outputs\Polaris-3.2.1-Windows-x64.exe）。
Releaseの/O2・/fp:strict、Qt・VC++の必要DLL、データ・ライセンスを維持する。
VC++再配布インストーラーと未使用のDXCコンパイラー2DLLは自動同梱しない。
圧縮前に必要メモリーを一度確保し、各ファイルを最終位置へ直接読み込む。SHA-256と展開検証は維持する。
通常は差分Buildで十分。Rebuildは全ソースを再コンパイルする必要がある場合だけ使う。
-Jobsの既定値は1。並列ビルドを確認済みの環境では-Jobs 2などを明示できる。

Visual Studio CommunityではPolaris.slnxまたはPolaris.slnを開く。
通常のRelease/x64の生成とF5は開発用GUIのままである。
配布時は［ツール］→［コマンドライン］→［開発者コマンドプロンプト］で、
ソリューションのフォルダーに移動して、既存Polarisプロジェクトの専用ターゲットを呼ぶ。

```bat
MSBuild "Polaris\Polaris.vcxproj" /t:PackagePolaris /p:Configuration=Release /p:Platform=x64
```

専用ターゲットも同じbuild_polaris.ps1を使用するため、生成方式はコマンドプロンプト版と同じ。
ZIPも作る場合は/p:PolarisCreateZip=trueを追加する。
出力先を明示する場合は/p:PolarisPackageDirectory="C:\任意の出力先\Polaris"を追加する。
VSの［ツール］→［外部ツール］に上記powershell.exeコマンドを登録してもよい。
その場合の初期ディレクトリは`$(SolutionDir)`、引数中のスクリプトは
`"$(SolutionDir)build_polaris.ps1" -Configuration Release -Package`とする。


使用有無のトグルをオフにしても設定を編集・保存できる。入力方式による制限は維持し、計算では使用する入力だけを検査する。

PayloadHardFlightAnimation.blendは機体とペイロードの弾道運動を同時に保存し、打ち上げからペイロード着地までをペイロード追従カメラで再生する。ペイロードの諸元モデルは円筒とし、ファイルモデルを機体と独立して選べる。

表示モデルは機体・ペイロードそれぞれの倍率とXYZ角度で手動調整する。自動補正は撤去し、既定は倍率1・角度0°とする。
