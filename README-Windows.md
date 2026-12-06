# hazkey for Windows (port)

[oem/7ka-Hiira/hazkey](https://github.com/7ka-Hiira/hazkey) の Windows 移植版です。
元の fcitx5 アドオンの代わりに、Windows の **Text Services Framework (TSF)** 上で動作する
ネイティブ IME (`hazkey.dll`) を実装しています。

## 構成

| コンポーネント | 内容 |
| --- | --- |
| `hazkey-server/` | Swift 製の変換エンジン (AzooKeyKanaKanjiConverter)。Windows では AF_UNIX の代わりに 127.0.0.1 の TCP を使用 |
| `windows-ime/` | TSF の `ITfTextInputProcessorEx` 実装。ローマ字入力・変換・候補選択・コミットを行う |
| `hazkey-settings/` | Qt 設定アプリ。Windows 版も `.github/workflows/build-windows.yml` の `settings` ジョブでビルドされます |
| `windows-build/` | Windows 用 CMake エントリポイント |
| `.github/workflows/build-windows.yml` | GitHub Actions による Windows ビルド |

### 通信プロトコル

元の実装と同じく、4 バイトのビッグエンディアン長 + protobuf ペイロードです。
Windows ではサーバーが `%LOCALAPPDATA%\hazkey\runtime\hazkey-server.port` に
使用ポート番号を書き、IME と設定アプリがそれを読みます。
IME 側は `libprotobuf` 依存を避けるため、必要なメッセージだけを扱う
軽量エンコーダ/デコーダ (`windows-ime/src/HazkeyProtocol.cpp`) を使っています。

### 設定ファイルの配置

| 種類 | Linux | Windows |
| --- | --- | --- |
| 設定 | `$XDG_CONFIG_HOME/hazkey` | `%APPDATA%\hazkey` |
| データ / 辞書 | `$XDG_DATA_HOME/hazkey` | `%LOCALAPPDATA%\hazkey` |
| 状態 (学習データ) | `$XDG_STATE_HOME/hazkey` | `%LOCALAPPDATA%\hazkey\state` |
| キャッシュ | `$XDG_CACHE_HOME/hazkey` | `%LOCALAPPDATA%\hazkey\cache` |
| ソケット/ポート | `$XDG_RUNTIME_DIR` | `%LOCALAPPDATA%\hazkey\runtime` |

## ビルド

GitHub Actions の `Build (Windows)` ワークフローが `windows-2022` ランナーで次を実行します。

1. Swift 6.4.3 ツールチェーンをインストール
2. `cmake -S windows-build -B D:\hazkey-build -G "Visual Studio 17 2022" -A x64`
3. `cmake --build ... --config Release`
4. `cmake --install ... --config Release`
5. `D:\hazkey-install` をアーティファクトとしてアップロード

成果物は次の構成になります。

```
hazkey-install/
  bin/
    hazkey.dll          # TSF IME
    hazkey-server.exe   # 変換サーバー
    install.bat
    uninstall.bat
  share/hazkey/
    Dictionary/
    emoji_all_E16.0.txt
```

現在の CI では Zenzai (AI 変換 / llama.cpp) は無効 (`HAZKEY_SERVER_ENABLE_ZENZAI=OFF`) です。
CPU 上の通常変換は利用できます。

## インストール

1. リリースまたは Actions のアーティファクトを展開する
2. `bin\install.bat` を管理者権限で実行する (`regsvr32 hazkey.dll`)
3. Windows の設定 → 時刻と言語 → 言語 → 日本語 → キーボード で
   「Hazkey Japanese Input」を追加する

`hazkey-server.exe` は IME の初回入力時に自動起動します。
手動で起動する場合は同一ディレクトリで実行してください。

## 操作

| キー | 動作 |
| --- | --- |
| 英数字 | ローマ字を入力し、ひらがなの先読み表示を行う |
| スペース / 変換 (Henkan) | 候補ウィンドウを開く |
| ↑ / ↓ | 候補を選択 |
| Tab / Space / Shift+Tab | 候補を次 / 前へ移動 |
| 1–9 / 0 | 候補ウィンドウの表示中の行に対応する候補を直接確定 (候補ウィンドウ内の数字ラベル) |
| Alt+数字 | 先読み候補リストから選択して確定 |
| ← / PageUp | 候補を前のページへ |
| → / PageDown | 候補を次のページへ |
| Enter | 選択中の候補を確定 (候補が無い場合は変換せず確定) |
| Escape / 無変換 (Muhenkan) | 変換をキャンセル |
| Backspace / Delete | 入力文字を削除 |
| F6–F10 | ひらがな / 全角カタカナ / 半角カタカナ / 全角英数 / 半角英数 に変換 |
| Ctrl+U / I / O / P / T | 同上の文字種へ直接変換 |

## 既知の制限

- `hazkey-settings` (Qt 設定アプリ) は `Qt settings / windows` ジョブでビルドされ、
  パッケージジョブが `settings/` サブディレクトリに同梱します
  (`hazkey-windows-bundle-*` アーティファクト)。
- サーバーは 1 クライアント同時接続のみ対応しています。TSF DLL はアプリ別プロセスに
  読み込まれるため、別アプリに切り替わると接続が入れ替わります。次回入力時に
  自動再接続するため実用上は動作しますが、マルチプロセス同時入力は非対応です。
  サーバーが異常終了した場合も、次回入力時に古いポートファイルを検出して
  サーバーを自動再起動します。
- Zenzai / llama.cpp は未対応です。
- 候補ウィンドウは独自の Win32 ウィンドウで、TSF の候補リスト UI とは統合されていません
  (マウスクリックでの候補選択とホイールでのページ送りには対応しています)。
- キー入力は `ToUnicodeEx` 経由のため、一部の特殊キーや IME 兼用キーボードでは
  挙動が異なる場合があります。

## ライセンス

MIT License (元リポジトリに準拠)。
