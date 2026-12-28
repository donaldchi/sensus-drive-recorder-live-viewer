# DR2 Viewer for the Sensus

ボルボ純正ドライブレコーダー「**ドライブレコーダー アドバンス DR2**」（Thinkware DR2-F）の録画を、Sensus（IHU 3.2）の画面で見るためのアプリです。
[nis057489/sensusdashcam](https://github.com/nis057489/sensusdashcam)（GPL-2.0）をもとに、DR2 との通信を加え、画面を日本語にしました。

**0.1.0（試作）** まだ車では動かしていません。DR2 との通信手順は MacBook から実物の DR2 で確かめ、アプリ自体は「にせ DR2」を相手にした PC 上のテストで確かめています。

> [!CAUTION]
> 非公式のソフトを入れると、ヘッドユニットを壊すおそれがあります。すべて自己責任でお使いください。**運転中に録画を見ないでください。**

## できること・できないこと

| | |
|---|---|
| 録画の一覧（常時録画・イベント・駐車中） | ✅ |
| 録画の再生（H.264、1920x1080） | ✅ 車のハードウェアデコーダーで再生します。早送り・一時停止はできません |
| ライブ映像 | ❌ DR2 のライブ映像は H.265 で、車のデコーダーは H.264 だけのため、まだ表示できません |
| ドラレコの設定変更・録画の停止・削除 | ❌ しません。送る命令は、接続・状態の取得・一覧・再生に必要なものだけです（`core/dr2.c` の `allowed`） |

## 使い方

1. 車の **設定 → Wi-Fi** で、ドラレコの Wi-Fi（`Volvo_…`）につなぎます。そのあいだ、車は Wi-Fi でインターネットに接続できません。
2. **DR2 Viewer** を開くと、ドラレコ（192.168.42.1）を見つけて、録画の一覧を表示します。
3. 録画をタップすると再生します。
4. 終わったら、Wi-Fi を元のネットワークに戻します。

- **ドラレコに同時につなげるのは 1 台だけです。** スマホやナビがドラレコの Wi-Fi に自動でつながらないようにしておいてください。
- 一覧の取得と再生のあいだ、ドラレコは「ファイル用のモード」になり、録画ファイルがそこで区切られます。アプリを閉じる・隠す・一覧に戻ると、通常の録画モードに戻します。アプリが急に終わっても、ドラレコは約 25 秒後に自分で通常の状態に戻ります。
- 同じ録画を続けて 2 回は再生できないことがあります（DR2 の仕様）。そのときは別の録画を選んでから戻ってください。

## 記録（ログ）

USB メモリに空のフォルダ `DR2-logs` を作って差し、アプリを 1 分ほど開いておくと、ログがコピーされます。`[dr2]` の行がドラレコとのやり取りです。Wi-Fi のパスワードなどはログに書きません。

## 入れ方（Homebrew）

Homebrew の **Repositories → Add repository** に次を入力します。

```
github.com/donaldchi/sensus-drive-recorder-live-viewer/tree/main/car
```

## ビルドとテスト

IHU 3.2 専用です。

```sh
pip install ziglang==0.17.1 pillow "unicorn>=2" PySide6-Essentials
python build.py                    # build/pkg: 車に入るアプリのフォルダ
python tests/test_host.py          # 通信と再生のテスト（ffmpeg と clang が必要。Linux / WSL / macOS）
python tests/test_unit.py          # 車用のプログラムを ARM エミュレーターで
```

`python tests/fakedr2.py build/clips/live.h264` で、にせ DR2 を単独で動かせます。DR2 の通信手順は [docs/DR2.md](docs/DR2.md) にまとめています。
もとの Dashcam の説明は [docs/README-upstream.md](docs/README-upstream.md) です。

## ライセンス

GPL-2.0（`LICENSE`）。`ihu/` は PolyForm Noncommercial 1.0.0 と MIT です（`ihu/LICENSE.md`、`ihu/openihu/LICENSE`）。詳しくは `NOTICE.txt`。
