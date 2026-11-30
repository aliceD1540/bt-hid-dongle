# BT→USB 配列変換ドングル（自作「かえうち」）

キーボードの設定が日本語配列（JIS）に固定されていて変えられないPCで、US配列のキーボードをUS配列として使うための自作ドングル。

```
HHKB #1 ─┐ (BLE)
          ├─▶ Pico 2 W（BLEで2台を受信 → 入力を合成 → US→JIS変換）─▶ USB HIDキーボード ─▶ PC（日本語配列の設定）
HHKB #2 ─┘
```

- 作者の環境や事情（使うPC、手元の配線など）は `CLAUDE.local.md` に書く（Gitに入れない）
- 使う人向けの説明（配線例、使い方、変換表）は `README.md` にある。機能を変えたら README も合わせて直す

## ハードウェア

- マイコン：Raspberry Pi Pico 2 WH（RP2350 + CYW43439）
- キーボード：HHKB Professional HYBRID（英語配列）×2台を**同時に**接続する。HHKBの無線はBluetooth 4.2 LE（BLE）
- 将来の拡張：有線キーボード（自作キーボード含む）の入力をPIO-USB（USBホスト）で受ける。Bluetooth Classic接続のキーボードへの対応も視野に入れる

### ピン割り当て

| 用途 | GPIO | Picoのピン | 備考 |
|---|---|---|---|
| ペアリング用ボタン | GP15 | 20番 | 内部プルアップを使う。押すとLOW |
| LED 1（HHKB #1） | GP16 | 21番 | HIGHで点灯（470Ωの集合抵抗を経由してGND） |
| LED 2（HHKB #2） | GP17 | 22番 | HIGHで点灯（同上） |
| GND | — | 18番 | |

- リセット用ボタンは付けていない。書き込みは、USB経由の自動リセット（picotoolのリセット口、または1200bpsでシリアルを開く）か、BOOTSELボタンを押しながらUSBケーブルを挿し直す方法で行う
- 本体のLED（CYW43経由）とBOOTSELボタンもプログラムから使える

## ファームウェアの要件（すべて実装済み）

1. **BLEでの受信**：HHKB 2台とBLEで同時に接続する（HID over GATTのホストとして動く）。ペアリング情報をフラッシュメモリに保存し、起動時やHHKBがスリープから戻ったときに自動で再接続する
2. **入力の合成**：キーボードごとに「押されている修飾キー」と「押されているキー」を別々に保持し、修飾キーはOR、押されているキーは和集合にまとめてから変換する。**必ず「合成 → 変換」の順にする**（左のHHKBでShift、右のHHKBで2 → `@` を正しく扱うため）
3. **US→JIS変換**：下の変換表に従う。PCに送るShiftの状態は、変換後に必要なものに付け替える。**Ctrl・Alt・GUI（Win）キーとの組み合わせは変換しない**（位置のまま送る）
4. **IMEの切り替え**：左Altを単独で押して離したら「無変換」（IMEオフ、HID 0x8B）、右Altなら「変換」（IMEオン、HID 0x8A）を送る
   - Altだけを押して離すとWindowsはメニューバーを選んだ状態にするので、Altを離す直前にF24（HID 0x73）を一瞬押したことにして防ぐ
   - Alt+` でもIMEを切り替えられる。Altとの組み合わせは変換しないので、JISのPCには「Alt＋半角/全角」として届き、これもIMEの切り替えになる。Alt単独押しの切り替えは、シリアルの `a` でオン・オフできる（初期値はオン）
   - 無変換・変換でIMEをオフ・オンにするには、PC側のIMEの設定（キーの割り当て）が必要な場合がある
5. **USB出力**：USB HIDキーボード（ブートプロトコル互換、6キー分の枠）。ほかに、ログと操作用のシリアル（CDC）と、picotool用のリセット口も出す（どちらも常に有効）
6. **ボタン**：短く押す＝ペアリング開始（60秒）、長く押す（5秒）＝ペアリング情報の消去
   - ペアリングのパスキーは毎回ランダム。ドングルがUSBキーボードとしてPCに打ち込む（メモ帳などを開いておく）ので、それをキーボードで打ってEnter
   - キーボードがパスキーの入力を待っている間にボタンを短く押すと、同じパスキーをもう一度打ち込む（それ以外のペアリング中の短押しは、これまでどおり探し直し）
7. **LED**：LED 1とLED 2で、HHKB #1と#2の状態を示す（点灯＝接続中、ゆっくり点滅＝ペアリング待ち、速い点滅＝接続処理中、消灯＝待っている／ペアリング情報なし）。ボタンを5秒押すと、離すまで両方速く点滅
   - 本体のLEDは、電源が入ったら点灯し、落ち着いたら消す（PCに認識されて、ペアリング済みのキーボードが全部つながったとき。遅くとも起動から30秒で消す。`main.c` の `ONBOARD_LED_MAX_ON_MS`）。一度消したら点けない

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
- 複数キーを同時に押していて、Shiftの要否が食い違う場合は、後に押したキーを優先する
- 変換はキーを押した瞬間に決め、離すまで変えない（`@` を押したまま先にShiftを離しても、`2` に変わらないように）
- 新しいキーと同時にPCへ送るShiftが変わるときは、先にShiftだけを変えたレポートを送ってから、キーを加えたレポートを送る
- 変換表を変えたら、表とJIS配列の文字の表が食い違っていないか確かめる（`keymap.c` の `conv_table` と `jis_plain`・`jis_shifted` を突き合わせる。シリアルの変換のログ（通常版では `l` でオンにする）で「★不一致」が出ないかでも確かめられる）

## 開発の進め方

0. テスト：LED 1・LED 2の点滅とボタン入力（シリアルに出力）。LEDの極性とスイッチの向きもここで確かめる
1. HHKBを1台BLEで接続し、受け取ったHIDレポートをシリアルに出す
2. 受け取った入力を、そのままUSBキーボードとしてPCへ流す（変換なし）
3. US→JIS変換とShiftの付け替えを入れる
4. 2台同時接続と入力の合成を入れる
5. IMEの切り替え、ペアリング用ボタン、LEDの状態表示、再接続まわりを仕上げる
6. （将来）PIO-USBで有線キーボードの入力に対応する

### 進み具合（2026-11-29時点）

- 手順0〜5は完了。US配列のWindowsで、2台同時接続・合成・US→JIS変換（ログでJISの見え方を確認）・Alt単独押しのIME切り替え・ランダムなパスキー（PCに打ち込む）でのペアリング・再接続・本体LEDの点灯と消灯を確認済み
- GitHubで公開済み（https://github.com/aliceD1540/bt-hid-dongle ）。README・LICENSE（MIT）あり
- 残っていること
  - pid.codesのPID `0x1209:0x200B` の審査待ち（2026-11-29に申請：https://github.com/pidcodes/pidcodes.github.com/pull/1410 ）。取り込まれたら、`src/usb_descriptors.c` の `USB_PID` を `0x200B` にし、テスト用PIDの警告のコメントとREADMEの注意書きを書き換える
  - HHKBのスリープから戻ったときの再接続の確認（後回しにした）
  - 実際の日本語配列のPCでの確認
  - 起動直後に1台がつながらなかった問題（下の「わかったこと」を参照）の経過観察
  - 手順6（PIO-USBで有線キーボードに対応）

## 技術構成（決定）

- Pico SDK 2.3.1（C）＋ BTstack（Pico SDK同梱。BLEのHIDホスト）＋ TinyUSB（Pico SDK同梱。USBデバイス）
- 参考にした既存のプロジェクト：jfedor2/hid-remapper（Pico系で、有線・Bluetoothの入力を変換してUSBで出す）。BTstackのサンプル `hog_host_demo` の流れも参考にした

## 開発環境

- VS Codeの「Raspberry Pi Pico」拡張機能を使う。SDK 2.3.1／Arm GCC 15_2_Rel1／picotool 2.3.1（`%USERPROFILE%\.pico-sdk` に入っている）
- 拡張機能はPython 3が必要。見つからないと「Python3 is not installed」のログを出して、通知なしにダウンロードが止まる。そのときはPython 3を入れて、VS Codeのユーザー設定 `raspberry-pi-pico.python3Path` で場所を指定する（プロジェクトの `.vscode` に書くと、ユーザー名入りのパスが公開されてしまうので書かない）
- コマンドラインでビルドするときは、`.pico-sdk` の下の `toolchain/15_2_Rel1/bin`・`cmake/v4.3.4/bin`・`ninja/v1.13.2` をPATHに足してから `cmake -S . -B build -G Ninja` → `ninja -C build`
- ビルドは2種類
  - 通常版：`build/`（BTstack内部の詳しいログなし）。VS Codeの Run はこちらを書き込む
  - 調査用：`build-debug/`（`cmake -S . -B build-debug -G Ninja -DBT_DEBUG_LOG=ON` で構成）。BTstack内部の詳しいログが出て、シリアルの `w` でHCIのパケットも表示できる。書き込みは `picotool load build-debug/bt_hid_dongle.elf -x --vid 0 -f`
- 書き込み：VIDがRaspberry Pi以外なので、picotoolには `--vid 0` を付ける（`.vscode/tasks.json` の Run Project に設定済み）。オプションの順番は `load <file> -x --vid 0 -f`（`-fx --vid 0` の順だとエラーになる）
- ソースは `src/`
  - `main.c`：全体の制御。メインループでBTstack（async_context）とUSB（`tud_task`）を交互に回す（`btstack_run_loop_execute()` は使わない）。ボタン・LED・シリアルのコマンドはBTstackのタイマーで5msごとに処理。2台の入力の合成もここ
  - `hog_host.c`：BLEのHIDホスト（スキャン・ペアリング・再接続・HIDレポートの解析）。キーボードは「枠」（#1・#2）ごとに管理し、ペアリング情報はTLVのタグ `BHD1`・`BHD2` に保存する
    - 再接続はBTstackの自動接続（ホワイトリスト）を使う。1台つながるたびに自動接続が止まるので、つながるたび・切れるたびに登録し直す（`update_auto_connect()`）。相手を指定した接続（ペアリング）やスキャンとは同時に使えないので、その間は自動接続を止める
    - ペアリングで入れる枠：空いている枠 → つながっていない枠（古いキーボードと入れ替え）。2台ともつながっていればペアリングしない。同じキーボードをペアリングし直したときは元の枠に入れる
    - パスキーは毎回BTstackがランダムに作る。`SM_EVENT_PASSKEY_DISPLAY_NUMBER` を受けたら、`main.c` の `on_passkey()` がUSBキーボードとしてPCに6桁＋スペースを打ち込む（数字キーはUS・JISで同じなので変換しない。Enterは送らない）。間を空けずに送るとPC側が取りこぼす（6桁のうち4桁しか出なかった）ので、`usb_kbd_send_after()` でレポートの間を25msずつ空ける
  - `keymap.c`：US→JIS変換とAlt単独押しのIME切り替え。「JIS配列のPCではこう見える」のログも出す
  - `usb_kbd.c`・`usb_descriptors.c`・`tusb_config.h`：USB（HIDキーボード＋CDC＋書き込み用のリセット口）。TinyUSBをアプリ側で直接使う。送るレポートはキューに積んで順に送る（押してすぐ離したキーが抜けないように）
  - `button.c`：チャタリング除去と短押し・長押し（5秒）の判定
  - `led.c`：LEDの点灯パターン（点灯・ゆっくり点滅・速い点滅）
  - `btstack_config.h`：BTstackの設定（接続数は2台分）、`dongle.gatt`：ドングル側のGATTデータベース
- BTstackのサンプル（`hog_host_demo.c` など）は独自ライセンスなのでコピーしない。流れを参考にして自分で書く

### シリアル（CDC）のコマンド

1文字で操作する（`h` で一覧）。`p` ペアリング開始、`e` ペアリング情報の消去、`s` 状態の表示、`x` 変換のオン・オフ、`a` Alt単独押しのIME切り替えのオン・オフ、`l` 変換のログのオン・オフ（初期値は通常版でオフ、調査用のビルドでオン。入力した記号がシリアルに出るため）、`v` すべてのレポートの表示、`d` 周りのHID機器を10秒間一覧表示（接続はしない）
- 調査用のビルドだけで使えるもの：`w` HCIのパケットの表示、`i`・`m`・`c` ペアリングの条件の切り替え。通常版では、PC上のプログラムがCOMポートからペアリングの条件を変えられないように無効にしている（`#if WANT_HCI_DUMP`）

## わかったこと

### HHKB Professional HYBRID のBLE

- 広告名は `HHKB-Hybrid_<番号>`、アドレスはrandom（static）。ペアリングモードは Fn+Q。同じHHKBのアドレスが、手順1のときと手順4のあとで1か所違っていた（`…42:9E:A6` → `…43:9E:A6`。理由は未確認）
- ペアリングは従来方式（LE Legacy Pairing。Secure Connectionsは使えない）。IO能力はKeyboardOnly
- そのため、ドングルが表示したパスキー6桁をHHKBで打ってEnterを押す方式になる。ふだん使うPCではシリアルを見られないので、パスキーはUSBキーボードとしてPCに打ち込んで見せる（以前は固定の `123456` にしていた）
- 入力レポートは、レポートID `01` ＋ブートプロトコルと同じ8バイト（修飾キー、予約、キー6個）。同じ内容のレポートが2回ずつ届くことがある

### BTstack（Pico SDK 2.3.1同梱）の落とし穴

- `ENABLE_LE_SECURE_CONNECTIONS` を有効にすると、初期設定で「Secure Connectionsだけを許す」モードになる。`sm_set_secure_connections_only_mode(false)` で切らないとHHKBとペアリングできない
- HIDSホストの数の設定は `MAX_NR_HIDS_HOSTS`（古い名前の `MAX_NR_HIDS_CLIENTS` は効かない。0個になって「Not enough memory to create client」になる）
- ペアリングモードのキーボードと接続するときは、古いペアリング情報を先に消す。残っていると再暗号化を試みて失敗する
- 自動接続（`gap_auto_connection_start`）は、1台つながると止まる（`le_connecting_request` がIDLEに戻る）。また、`gap_connect` とは同時に使えない（どちらかが動いていると、もう片方は COMMAND_DISALLOWED になる）

### TinyUSB・picotool

- TinyUSBをアプリ側で使う（`tinyusb_device` をリンクする）と、Pico SDKはUSBの記述子・初期化・定期処理・書き込みモードへの切り替えを用意しなくなる。記述子は自分で書き、`tusb_init()` を `stdio_init_all()` より前に呼び、`tud_task()` を自分で回す。書き込みモードへの切り替えは `PICO_ENABLE_USB_RESET_VIA_BAUD_RATE` などを CMakeLists.txt で有効にする
- picotoolは、書き込みモードに切り替えたあと、同じシリアル番号の機器を探し直す。USBのシリアル番号を固定の文字列にすると見つけられないので、チップ固有のIDにする

### 未解決の問題

- 書き込み直後（起動直後）に、2台のうち1台（#2）だけがつながり、もう1台（#1）が「待っている」のまま、つながらなかったことが1回あった。#1は保存したのと同じアドレスで再接続待ちの広告を出していた（シリアルの `d` で確認）。再起動したら2台ともつながり、再現していない
- 保険として、つながっていないキーボードがあれば30秒ごとに自動接続を登録し直すようにした（`hog_host.c` の `on_rearm_timer`）
- また起きたら、調査用のビルドでシリアルの `w`（HCIのパケットの表示）を使ってログを取る

## USBの識別情報（決定）

- メーカー名（Manufacturer）：`project-grimoire.dev`（LICENSEの著作権者、pid.codesの持ち主と同じ）
- 製品名（Product）：`US-JIS Keyboard Adapter`（pid.codesに登録する名前も同じ）
- シリアル番号：チップ固有のID（Pico SDKの標準と同じ）
- VID/PID：いまはpid.codesのテスト用ID `0x1209:0x0001`。テスト用IDは共用でほかの機器と重複し、再配布・販売・製造する機器には使えない（pid.codesの規約。ソースとREADMEに警告を書いてある）。専用のPID `0x1209:0x200B` を申請中（持ち主 `project-grimoire.dev`）

## リポジトリ・Git

- GitHub：https://github.com/aliceD1540/bt-hid-dongle （公開、ブランチ `main`）
- コミットの作者は、このリポジトリだけの設定で、GitHubの非公開アドレス（`...@users.noreply.github.com`）にしてある
- Gitに入れないもの（`.gitignore`）：`build/`・`build-debug/`、`CLAUDE.local.md`（個人用のメモ）、`.github/`（エディタの拡張機能が自動で作ったファイル）
- コミットメッセージは日本語で書く
- pid.codesへの申請は、フォーク `aliceD1540/pidcodes.github.com` のブランチ `add-1209-200B` から出している

## 公開にあたっての注意

- 誰でも使えるように公開しているので、READMEに「職場などで使う場合は、持ち込みのUSB機器やBluetooth機器についてのルールを確認の上使うこと」という注意書きを入れてある

## ライセンス（決定）

- このプロジェクトのコードはMITライセンス。著作権者の表記は `project-grimoire.dev`（`Copyright (c) 2026 project-grimoire.dev`）
- 商用での利用は考えていない
- 依存ライブラリは、それぞれ元のライセンスに従う：Pico SDK（BSD-3-Clause）、TinyUSB（MIT）、BTstack（BlueKitchenの独自ライセンス。Raspberry Piの使用許諾 `LICENSE.RP` により、Pico W・Pico WH・Pico 2 W・Pico 2 WH・RM2 とそれらを使った製品でのみ使える）
- READMEに「Pico SDK同梱のBTstackを使用（BTstackのライセンスに従う）」と明記してある
- `src/btstack_config.h` は pico-examples（BSD-3-Clause）の設定を元にしている

## 有線キーボード用USBポート（将来の拡張・要件）

Bluetoothと同様に、有線キーボードも2台同時に接続できるようにする。PIO-USB（Pico-PIO-USB）で、USBホストのポート（USB-Aメス端子）を2つ増設する。

| ポート | D+ | D− | GND | 電源 |
|---|---|---|---|---|
| USBポート1 | GP2（4番ピン） | GP3（5番ピン） | 3番ピン | VBUS（40番ピン） |
| USBポート2 | GP4（6番ピン） | GP5（7番ピン） | 8番ピン | VBUS（40番ピン） |

- D−はD+の次の番号のGPIOにする（Pico-PIO-USBの初期設定）
- 2台の有線キーボードからの入力も、Bluetoothの2台と同じく「合成 → 変換」の流れに入れる（入力元は最大4台）
- 実装時に確認すること：Pico-PIO-USBで2ポート同時に使えるか（設定方法）、Bluetooth用のチップ（CYW43）の通信で使っているPIOとぶつからないか、PIO-USBに専用のCPUコアが必要か
- RP2350の初期ロット（A2）には、エラッタRP2350-E9（入力ピンのリーク電流）がある。チップの刻印がA2の場合は、D+とD−に外付けのプルダウン抵抗（8.2kΩ以下）が必要になる可能性がある。A4では修正済み
- 電源はPCのUSBポートからVBUS経由で取る（USB 2.0で合計500mA）。電流を多く使うキーボード（RGBライティングなど）2台では足りない可能性がある
