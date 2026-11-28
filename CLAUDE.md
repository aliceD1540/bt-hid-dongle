# BT→USB 配列変換ドングル（自作「かえうち」）

キーボードの設定が日本語配列（JIS）に固定されていて変えられないPCで、US配列のキーボードをUS配列として使うための自作ドングル。

```
HHKB #1 ─┐ (BLE)
          ├─▶ Pico 2 W（BLEで2台を受信 → 入力を合成 → US→JIS変換）─▶ USB HIDキーボード ─▶ PC（日本語配列の設定）
HHKB #2 ─┘
```

作者の環境や事情（使うPC、手元の配線など）は `CLAUDE.local.md` に書く（Gitに入れない）。

## ハードウェア

- マイコン：Raspberry Pi Pico 2 WH（RP2350 + CYW43439）
- キーボード：HHKB Professional HYBRID（英語配列）×2台を**同時に**接続する。HHKBの無線はBluetooth 4.2 LE（BLE）
- 将来の拡張：有線キーボード（自作キーボード含む）の入力をPIO-USB（USBホスト）で受ける。Bluetooth Classic接続のキーボードへの対応も視野に入れる

### ピン割り当て

| 用途 | GPIO | Picoのピン | 備考 |
|---|---|---|---|
| ペアリング用ボタン | GP15 | 20番 | 内部プルアップを使う。押すとLOW |
| LED 1 | GP16 | 21番 | HIGHで点灯（470Ωの集合抵抗を経由してGND） |
| LED 2 | GP17 | 22番 | HIGHで点灯（同上） |
| GND | — | 18番 | |

- リセット用ボタンは付けていない。書き込みは、USBのシリアル（CDC）経由の自動リセット、またはBOOTSELボタンを押しながらUSBケーブルを挿し直す方法で行う
- 本体のLED（CYW43経由）とBOOTSELボタンもプログラムから使える

## ファームウェアの要件

1. **BLEでの受信**：HHKB 2台とBLEで同時に接続する（HID over GATTのホストとして動く）。ペアリング情報をフラッシュメモリに保存し、起動時やHHKBがスリープから戻ったときに自動で再接続する
2. **入力の合成**：キーボードごとに「押されている修飾キー」と「押されているキー」を別々に保持し、修飾キーはOR、押されているキーは和集合にまとめてから変換する。**必ず「合成 → 変換」の順にする**（左のHHKBでShift、右のHHKBで2 → `@` を正しく扱うため）
3. **US→JIS変換**：下の変換表に従う。PCに送るShiftの状態は、変換後に必要なものに付け替える。**Ctrl・Alt・GUI（Win）キーとの組み合わせは変換しない**（位置のまま送る）
4. **IMEの切り替え**：左Altを単独で押して離したら「無変換」（IMEオフ、HID 0x8B）、右Altなら「変換」（IMEオン、HID 0x8A）を送る（変更可）
   - Altだけを押して離すとWindowsはメニューバーを選んだ状態にするので、Altを離す直前にF24（HID 0x73）を一瞬押したことにして防ぐ
   - Alt+` でもIMEを切り替えられる。Altとの組み合わせは変換しないので、JISのPCには「Alt＋半角/全角」として届き、これもIMEの切り替えになる。Alt単独押しの切り替えは、シリアルの `a` でオン・オフできる（初期値はオン）
   - 無変換・変換でIMEをオフ・オンにするには、PC側のIMEの設定（キーの割り当て）が必要な場合がある
5. **USB出力**：USB HIDキーボード（ブートプロトコル互換、6キー分の枠）。開発中はシリアル（CDC）も同時に出してログと自動リセットに使う
6. **ボタン**：短く押す＝ペアリング開始、長く押す（5秒）＝ペアリング情報の消去
7. **LED**：LED 1とLED 2で、HHKB #1と#2の接続状態を示す（点灯＝接続中、点滅＝ペアリング待ちなど）

### US→JIS変換表

PCはJIS配列として解釈するので、US配列で打ちたい文字を、JIS配列でその文字が出るキー（HIDのキー番号）とShiftの状態に置き換える。

| US配列での文字 | USのキー（HID） | JISで送るキー（HID） | Shift |
|---|---|---|---|
| `` ` `` | 0x35 | 0x2F（@） | あり |
| `~` | Shift+0x35 | 0x2E（^） | あり |
| `@` | Shift+0x1F（2） | 0x2F（@） | なし |
| `^` | Shift+0x23（6） | 0x2E（^） | なし |
| `&` | Shift+0x24（7） | 0x23（6） | あり |
| `*` | Shift+0x25（8） | 0x34（:） | あり |
| `(` | Shift+0x26（9） | 0x25（8） | あり |
| `)` | Shift+0x27（0） | 0x26（9） | あり |
| `_` | Shift+0x2D（-） | 0x87（ろ） | あり |
| `=` | 0x2E | 0x2D（-） | あり |
| `+` | Shift+0x2E | 0x33（;） | あり |
| `[` | 0x2F | 0x30（[） | なし |
| `{` | Shift+0x2F | 0x30（[） | あり |
| `]` | 0x30 | 0x31（]） | なし |
| `}` | Shift+0x30 | 0x31（]） | あり |
| `\` | 0x31 | 0x87（ろ） | なし |
| `\|` | Shift+0x31 | 0x89（¥） | あり |
| `:` | Shift+0x33（;） | 0x34（:） | なし |
| `'` | 0x34 | 0x24（7） | あり |
| `"` | Shift+0x34 | 0x1F（2） | あり |

上記以外（英字、数字、`- ; , . /` とそのShift側の `! # $ % < > ?`、Enter・Tab・矢印などの制御キー）は変換せずにそのまま送る。

- 「Shiftなし」で送る文字は、ユーザーがShiftを押していても、そのキーを押している間はPCに送るShiftを外す
- 複数キーを同時に押していて、Shiftの要否が食い違う場合は、後に押したキーを優先する（決定）
- 変換はキーを押した瞬間に決め、離すまで変えない（`@` を押したまま先にShiftを離しても、`2` に変わらないように）
- 新しいキーと同時にPCへ送るShiftが変わるときは、先にShiftだけを変えたレポートを送ってから、キーを加えたレポートを送る

## 開発の進め方

0. テスト：LED 1・LED 2の点滅とボタン入力（シリアルに出力）。LEDの極性とスイッチの向きもここで確かめる
1. HHKBを1台BLEで接続し、受け取ったHIDレポートをシリアルに出す
2. 受け取った入力を、そのままUSBキーボードとしてPCへ流す（変換なし）
3. US→JIS変換とShiftの付け替えを入れる
4. 2台同時接続と入力の合成を入れる
5. IMEの切り替え、ペアリング用ボタン、LEDの状態表示、再接続まわりを仕上げる
6. （将来）PIO-USBで有線キーボードの入力に対応する

### 進み具合（2026-11-29時点）

- 手順0〜5は完了。US配列のWindowsで、2台同時接続・合成・US→JIS変換（ログでJISの見え方を確認）・Alt単独押しのIME切り替え・固定パスキーでのペアリング・再接続を確認済み
- 残っていること
  - HHKBのスリープから戻ったときの再接続の確認（後回しにした）
  - 実際の日本語配列のPCでの確認
  - 起動直後に1台がつながらなかった問題（下の「HHKB・BTstackについてわかったこと」を参照）の経過観察
  - pid.codesへのPIDの申請（申請の条件だったGitHubでの公開は済んだ：https://github.com/aliceD1540/bt-hid-dongle 、MITのLICENSEつき）

## 技術選定（案、未確定）

- Pico SDK（C）＋ BTstack（BLEのHIDホスト。`hog_host_demo` のサンプルが参考になる）＋ TinyUSB（USBキーボード）
- 参考になる既存のプロジェクト：jfedor2/hid-remapper（Pico系で、有線・Bluetoothの入力を変換してUSBで出す）

## 開発環境

- VS Codeの「Raspberry Pi Pico」拡張機能を使う。SDK 2.3.1／Arm GCC 15_2_Rel1／picotool 2.3.1（`%USERPROFILE%\.pico-sdk` に入っている）
- 拡張機能はPython 3が必要。見つからないと「Python3 is not installed」のログを出して、通知なしにダウンロードが止まる。そのときはPython 3を入れて、VS Codeのユーザー設定 `raspberry-pi-pico.python3Path` で場所を指定する（プロジェクトの `.vscode` に書くと、ユーザー名入りのパスが公開されてしまうので書かない）
- コマンドラインでビルドするときは、`.pico-sdk` の下の `toolchain/15_2_Rel1/bin`・`cmake/v4.3.4/bin`・`ninja/v1.13.2` をPATHに足してから `cmake -S . -B build -G Ninja` → `ninja -C build`
- ソースは `src/`
  - `main.c`：全体の制御。メインループでBTstack（async_context）とUSB（`tud_task`）を交互に回す。ボタン・LED・シリアルのコマンドはBTstackのタイマーで5msごとに処理
  - `hog_host.c`：BLEのHIDホスト（スキャン・ペアリング・再接続・HIDレポートの解析）。キーボードは「枠」（#1・#2）ごとに管理し、ペアリング情報はTLVのタグ `BHD1`・`BHD2` に保存する
    - 再接続はBTstackの自動接続（ホワイトリスト）を使う。1台つながるたびに自動接続が止まるので、つながるたび・切れるたびに登録し直す（`update_auto_connect()`）。相手を指定した接続（ペアリング）とは同時に使えないので、ペアリングの間は自動接続を止める
    - ペアリングで入れる枠：空いている枠 → つながっていない枠（古いキーボードと入れ替え）。2台ともつながっていればペアリングしない。同じキーボードをペアリングし直したときは元の枠に入れる
  - `keymap.c`：US→JIS変換。「JIS配列のPCではこう見える」のログも出す
  - `usb_kbd.c`・`usb_descriptors.c`・`tusb_config.h`：USB（HIDキーボード＋CDC＋書き込み用のリセット口）。TinyUSBをアプリ側で直接使う
  - `button.c`：チャタリング除去と短押し・長押し（5秒）の判定
  - `led.c`：LEDの点灯パターン（点灯・ゆっくり点滅・速い点滅）
  - `btstack_config.h`：BTstackの設定（接続数は2台分）、`dongle.gatt`：ドングル側のGATTデータベース
- BTstackのサンプル（`hog_host_demo.c` など）は独自ライセンスなのでコピーしない。流れを参考にして自分で書く

## HHKB・BTstackについてわかったこと（手順1で確認）

- HHKB Professional HYBRIDのBLE
  - 広告名は `HHKB-Hybrid_<番号>`、アドレスはrandom（static）。ペアリングモードは Fn+Q
  - ペアリングは従来方式（LE Legacy Pairing。Secure Connectionsは使えない）。IO能力はKeyboardOnly
  - そのため、ドングルが表示したパスキー6桁をHHKBで打ってEnterを押す方式になる。ふだん使うPCではシリアルを見られないので、パスキーは固定の `123456` にした（決定。`hog_host.c` の `HOG_FIXED_PASSKEY`）
  - 入力レポートは、レポートID `01` ＋ブートプロトコルと同じ8バイト（修飾キー、予約、キー6個）。同じ内容のレポートが2回ずつ届くことがある
- BTstack（Pico SDK 2.3.1同梱）の落とし穴
  - `ENABLE_LE_SECURE_CONNECTIONS` を有効にすると、初期設定で「Secure Connectionsだけを許す」モードになる。`sm_set_secure_connections_only_mode(false)` で切らないとHHKBとペアリングできない
  - HIDSホストの数の設定は `MAX_NR_HIDS_HOSTS`（古い名前の `MAX_NR_HIDS_CLIENTS` は効かない。0個になって「Not enough memory to create client」になる）
  - ペアリングモードのキーボードと接続するときは、古いペアリング情報を先に消す。残っていると再暗号化を試みて失敗する
- 未解決の問題：書き込み直後（起動直後）に、2台のうち1台（#2）だけがつながり、もう1台（#1）が「待っている」のまま、つながらなかったことが1回あった。#1は保存したのと同じアドレスで再接続待ちの広告を出していた（シリアルの `d` で確認）。再起動したら2台ともつながり、再現していない。保険として、つながっていないキーボードがあれば30秒ごとに自動接続を登録し直すようにした（`hog_host.c` の `on_rearm_timer`）。また起きたら、調査用のビルド（`build-debug`、`BT_DEBUG_LOG=ON`）でシリアルの `w`（HCIのパケットの表示）を使ってログを取る
- BTstack内部の詳しいログは、初期値ではオフ。調べるときは `cmake -S . -B build -G Ninja -DBT_DEBUG_LOG=ON` で構成し直してビルドする（`WANT_HCI_DUMP=1` と `ENABLE_LOG_INFO` が有効になる）。戻すときは `-DBT_DEBUG_LOG=OFF`
- アプリのログ（`[BLE]`・`[変換]`・`[IME]` など）はシリアルのコマンドで切り替える（`l`：変換のログ、`v`：すべてのレポート）

## 運用上の注意

- GitHubで公開して誰でも使えるようにするので、READMEには「職場などで使う場合は、持ち込みのUSB機器やBluetooth機器についてのルールを確認の上使うこと」という注意書きを入れる

## USBの識別情報（決定）

- メーカー名（Manufacturer）：`project-grimoire.dev`（LICENSEの著作権者、pid.codesの持ち主と同じ）
- 製品名（Product）：`US-JIS Keyboard Adapter`（pid.codesに登録する名前も同じ）
- pid.codesに登録する持ち主：`project-grimoire.dev`
- シリアル番号：チップ固有のID（Pico SDKの標準と同じ）。固定の文字列にすると、picotoolが書き込みモードに切り替えたあとに同じ機器を探し直せず、自動書き込みが失敗するため
- 書き込み：VIDがRaspberry Pi以外なので、picotoolには `--vid 0` を付ける（`.vscode/tasks.json` の Run Project に設定済み）。オプションの順番は `load <file> -x --vid 0 -f`（`-fx --vid 0` の順だとエラーになる）
- VID/PID：pid.codes（VID 0x1209）から専用のPIDを取得する予定。取得するまではテスト用ID `0x1209:0x0001` を使う（テスト用IDは他者と重複するため、テスト環境以外では使わない）
- pid.codesに申請する条件：ソースコードのリポジトリを公開し、OSI承認のライセンスでLICENSEファイルを置くこと。条件を満たしてから申請する

## ライセンス（決定）

- このプロジェクトのコードはMITライセンスで公開する。著作権者の表記は `project-grimoire.dev`（例：`Copyright (c) 2026 project-grimoire.dev`）
- リポジトリはGitHubで公開し、ルートにLICENSEファイル（MIT）を置く（pid.codesの申請条件）
- 商用での利用は考えていない
- 依存ライブラリは、それぞれ元のライセンスに従う：Pico SDK（BSD-3-Clause）、TinyUSB（MIT）、BTstack（BlueKitchenの独自ライセンス。Raspberry Piの使用許諾 `LICENSE.RP` により、Pico W・Pico WH・Pico 2 W・Pico 2 WH・RM2 とそれらを使った製品でのみ使える）
- READMEに「Pico SDK同梱のBTstackを使用（BTstackのライセンスに従う）」と明記する
