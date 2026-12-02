// 手順4：HHKBを2台BLEで同時に接続し、入力を合成 → US→JIS変換をしてからUSBキーボードとしてPCへ流す
//
// - 合成は「修飾キーはOR、押されているキーは和集合」。必ず合成 → 変換の順にする
// - 変換は keymap.c。シリアルに「JIS配列のPCではこう見える」を表示する（US配列のPCのままで確かめられる）
// - USBは「キーボード（HID）＋シリアル（CDC、ログ用）＋書き込み用のリセット口」
// - 起動するとBluetoothを起動し、ペアリング済みのキーボードがあれば接続を待つ。なければペアリング待ちになる
// - ボタン：1回押す＝状態の確認、2回押す＝ペアリング開始、5秒押す＝ペアリング情報の消去
//   外付けのボタン（GP15）と本体のBOOTSELボタンの、どちらでも同じ操作ができる
// - LED 1・LED 2：HHKB #1・#2の状態（点灯＝接続中、ゆっくり点滅＝ペアリング待ち、速い点滅＝接続処理中、
//   消灯＝待っている／ペアリング情報なし）。ボタンを5秒押すと、離すまで両方速く点滅。
//   点灯のまま落ち着いている間は暗くする（状態が変わったときと1回押しのときは、しばらく明るく点ける）
// - 本体LED：つながっている台数などを点滅で示す（onboard_led.c）。外付けのLEDがなくても状態がわかるように
// - シリアルからも操作できる（h でヘルプ）

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "pico/cyw43_arch.h"
#include "btstack.h"
#if WANT_HCI_DUMP
#include "hci_dump.h"
#endif

#include "board_pins.h"
#include "button.h"
#include "hog_host.h"
#include "keymap.h"
#include "led.h"
#include "onboard_led.h"
#include "usb_kbd.h"

#define LONG_PRESS_MS    5000
#define POLL_INTERVAL_MS 5

static button_t button;
static led_t leds[HOG_MAX_KEYBOARDS];  // LED 1 = HHKB #1、LED 2 = HHKB #2
static btstack_timer_source_t poll_timer;

// キーボードごとの最新の入力（合成の材料）
static hog_keyboard_report_t kb_reports[HOG_MAX_KEYBOARDS];

// ---- キーの名前（ログ表示用。US配列での名前） ----

static const char *key_name(uint8_t k) {
    static char buf[8];
    static const char *const names_04_38[] = {
        "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s",
        "t", "u", "v", "w", "x", "y", "z", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Enter",
        "Esc", "BS", "Tab", "Space", "-", "=", "[", "]", "\\", "#(非US)", ";", "'", "`", ",", ".", "/",
    };
    if (k >= 0x04 && k <= 0x38) return names_04_38[k - 0x04];
    if (k >= 0x3A && k <= 0x45) {
        snprintf(buf, sizeof(buf), "F%d", k - 0x3A + 1);
        return buf;
    }
    switch (k) {
    case 0x39: return "CapsLock";
    case 0x49: return "Insert";
    case 0x4A: return "Home";
    case 0x4B: return "PageUp";
    case 0x4C: return "Delete";
    case 0x4D: return "End";
    case 0x4E: return "PageDown";
    case 0x4F: return "→";
    case 0x50: return "←";
    case 0x51: return "↓";
    case 0x52: return "↑";
    default:
        snprintf(buf, sizeof(buf), "0x%02X", k);
        return buf;
    }
}

static bool verbose = false;  // 受け取ったレポートと、PCへ送るレポートをすべてログに出す

static void print_report(const char *tag, uint8_t modifiers, const uint8_t keys[6]) {
    static const char *const mod_names[8] = {"LCtrl", "LShift", "LAlt", "LGUI",
                                             "RCtrl", "RShift", "RAlt", "RGUI"};
    printf("%s 修飾=%02X", tag, modifiers);
    for (int i = 0; i < 8; i++) {
        if (modifiers & (1u << i)) printf(" %s", mod_names[i]);
    }
    printf(" ／ キー:");
    bool any = false;
    for (int i = 0; i < 6; i++) {
        if (keys[i]) {
            printf(" %s", key_name(keys[i]));
            any = true;
        }
    }
    if (!any) printf(" (なし)");
    printf("\n");
}

static void on_keyboard(int slot, const hog_keyboard_report_t *r) {
    if (verbose) {
        char tag[24];
        snprintf(tag, sizeof(tag), "[キー #%d]", slot + 1);
        print_report(tag, r->modifiers, r->keys);
    }
    kb_reports[slot] = *r;

    // 手順4：合成してから変換する（必ずこの順。左のHHKBでShift、右のHHKBで2 → '@' を正しく扱うため）
    //   修飾キーはOR、押されているキーは和集合（同じキーは1つにまとめ、6個を超えた分は捨てる）
    hid_kbd_report_t in = {0};
    int n_keys = 0;
    for (int s = 0; s < HOG_MAX_KEYBOARDS; s++) {
        in.modifiers |= kb_reports[s].modifiers;
        for (int k = 0; k < 6; k++) {
            uint8_t key = kb_reports[s].keys[k];
            if (key == 0) continue;
            bool dup = false;
            for (int j = 0; j < n_keys; j++) {
                if (in.keys[j] == key) dup = true;
            }
            if (!dup && n_keys < 6) in.keys[n_keys++] = key;
        }
    }
    if (verbose && HOG_MAX_KEYBOARDS > 1) print_report("[合成]", in.modifiers, in.keys);

    // US→JIS変換をしてからPCへ送る
    hid_kbd_report_t out[KEYMAP_MAX_OUT];
    int n = keymap_process(&in, out);
    for (int i = 0; i < n; i++) {
        if (verbose) print_report("[送信]", out[i].modifiers, out[i].keys);
        usb_kbd_send(out[i].modifiers, out[i].keys);
    }
}

static void on_hog_state(int slot, hog_state_t state) {
    led_pattern_t pattern;
    switch (state) {
    case HOG_STATE_READY:       pattern = LED_PATTERN_ON; break;
    case HOG_STATE_SCANNING:    pattern = LED_PATTERN_BLINK_SLOW; break;
    case HOG_STATE_CONNECTING:  pattern = LED_PATTERN_BLINK_FAST; break;
    case HOG_STATE_WAIT_DEVICE:
    case HOG_STATE_IDLE:
    case HOG_STATE_OFF:
    default:                    pattern = LED_PATTERN_OFF; break;
    }
    if (pattern == leds[slot].pattern) return;
    led_set_pattern(&leds[slot], pattern);

    // 接続状況が変わったら（つながった・切れた・ペアリング待ちになったなど）、
    // 変わった方だけでなく両方のLEDをしばらく明るく点ける（もう片方の状態も見やすいように）
    uint32_t now = btstack_run_loop_get_time_ms();
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) led_wake(&leds[i], now);
}

// ペアリングのパスキーを、USBキーボードとしてPCに打ち込む（メモ帳などを開いておけば、そこに6桁が出る）。
// 数字キー（HID 0x1E〜0x27）はUS配列とJIS配列で同じなので、変換を通さずに直接送る。
// 区切りとして最後にスペースを打つ（Enterは送らない。別の画面にフォーカスがあったときに確定などが起きないように）
// レポートの間に PASSKEY_TYPE_GAP_MS ずつ待つ（間を空けずに送ると、PC側（特にIMEがオンのとき）が取りこぼす）。
// パスキー待ちの間にボタンを2回押すと、もう一度打ち込む（hog_host_start_pairing → 同じパスキーでここが呼ばれる）
#define PASSKEY_TYPE_GAP_MS 25

static void on_passkey(uint32_t passkey) {
    static const uint8_t digit_keys[10] = {0x27, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26};  // 0〜9
    static const uint8_t none[6] = {0};
    char digits[8];
    snprintf(digits, sizeof(digits), "%06lu", (unsigned long)(passkey % 1000000u));
    // 6桁＋スペースの「押す・離す」で14個。前の打ち込みが終わっていないなど、キューに空きが足りなければ打たない
    // （あふれると最後のレポートが上書きされ、数字が抜ける）
    if (usb_kbd_free_slots() < 14) {
        printf("[ペアリング] まだ前の打ち込みの途中なので、パスキー %s は打ち込みません\n", digits);
        return;
    }
    printf("[ペアリング] パスキー %s をPCに打ち込みます\n", digits);
    for (int i = 0; digits[i]; i++) {
        uint8_t keys[6] = {digit_keys[digits[i] - '0']};
        usb_kbd_send_after(0, keys, PASSKEY_TYPE_GAP_MS);
        usb_kbd_send_after(0, none, PASSKEY_TYPE_GAP_MS);  // 同じ数字が続いても2回打たれるように、毎回離す
    }
    const uint8_t space[6] = {0x2C};
    usb_kbd_send_after(0, space, PASSKEY_TYPE_GAP_MS);
    usb_kbd_send_after(0, none, PASSKEY_TYPE_GAP_MS);
    // PCからはすべてのキーが離されたように見えるので、変換側の「押されているキー」の記録も消しておく
    keymap_reset();
}

// ---- 操作 ----

static void print_help(void) {
    printf("\n--- 操作 ---\n");
    printf("  ボタン（外付けのボタンでも、本体のBOOTSELボタンでもよい）\n");
    printf("  ボタン1回押し : 状態の確認（本体LEDで台数を表示し直し、シリアルに状態を表示する。PCには何も打ち込まない）\n");
    printf("  ボタン2回押し / p : ペアリング開始（HHKBは Fn+Q でペアリングモードにする）。ペアリング中なら探し直し、パスキー待ちの間なら、パスキーをもう一度打ち込む\n");
    printf("  ボタン5秒長押し / e : ペアリング情報の消去\n");
    printf("  s : いまの状態を表示\n");
    printf("  d : 周りでHIDの広告を出している機器を10秒間一覧表示（調査用。接続はしない）\n");
    printf("  x : US→JIS変換のオン・オフ\n");
    printf("  l : 変換のログ（JIS配列のPCでの見え方）のオン・オフ（いま：%s）\n", keymap_log_enabled() ? "オン" : "オフ");
    printf("  v : 受け取った／送ったレポートをすべて表示するかのオン・オフ\n");
#if WANT_HCI_DUMP
    printf("  --- 調査用（BT_DEBUG_LOG=ON のビルドだけ）---\n");
    printf("  i : ペアリング時に名乗る入出力の能力を切り替える\n");
    printf("  m : MITM保護の要求を切り替える\n");
    printf("  c : Secure Connectionsの使用を切り替える\n");
    printf("  w : Bluetoothチップとのやり取り（HCIのパケット）の表示のオン・オフ\n");
#endif
    printf("  h : この表示\n\n");
    hog_host_print_security();
}

static void handle_serial_command(int c) {
    switch (c) {
    case 'p': hog_host_start_pairing(); break;
    case 'e': hog_host_erase_bondings(); break;
    case 's':
        hog_host_print_status();
        hog_host_print_security();
        break;
    case 'd': hog_host_survey(); break;
#if WANT_HCI_DUMP
    case 'w': {
        // Bluetoothチップとのやり取り（HCIのパケット）の表示。周りの機器の広告も出るので量が多い
        static bool packet_log = false;
        packet_log = !packet_log;
        hci_dump_enable_packet_log(packet_log);
        printf("[ログ] HCIのパケットの表示：%s\n", packet_log ? "オン" : "オフ");
        break;
    }
#endif
    case 'x':
        keymap_set_enabled(!keymap_enabled());
        printf("[変換] US→JIS変換：%s\n", keymap_enabled() ? "オン" : "オフ（そのまま送る）");
        break;
    case 'l':
        keymap_set_log(!keymap_log_enabled());
        printf("[変換] 変換のログ：%s\n", keymap_log_enabled() ? "オン" : "オフ");
        break;
    case 'v':
        verbose = !verbose;
        hog_host_set_report_log(verbose);
        printf("[ログ] すべてのレポートの表示：%s\n", verbose ? "オン" : "オフ");
        break;
#if WANT_HCI_DUMP
    // ペアリングの条件の切り替えは、調査用のビルドだけで使える
    // （通常版では、PC上のプログラムがCOMポートから条件を変えられないように）
    case 'i': hog_host_cycle_io_capability(); break;
    case 'm': hog_host_toggle_mitm(); break;
    case 'c': hog_host_toggle_sc(); break;
#endif
    case 'h': case '?': print_help(); break;
    case '\r': case '\n': break;
    default: printf("不明なコマンド '%c'（h でヘルプ）\n", c); break;
    }
}

static void poll_handler(btstack_timer_source_t *ts) {
    uint32_t now = btstack_run_loop_get_time_ms();

    int c = getchar_timeout_us(0);
    if (c != PICO_ERROR_TIMEOUT) handle_serial_command(c);

    switch (button_poll(&button, now)) {
    case BUTTON_EVENT_SINGLE:
        // 状態の確認。押したときにフォーカスのある窓に文字が入らないよう、PCには何も打ち込まない
        printf("[ボタン] 1回押し → 状態の確認\n");
        hog_host_print_status();
        for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) led_wake(&leds[i], now);  // しばらく明るく点ける
        onboard_led_wake(now);  // 本体LEDの台数の表示を再開する
        break;
    case BUTTON_EVENT_DOUBLE:
        printf("[ボタン] 2回押し → ペアリング開始\n");
        hog_host_start_pairing();
        break;
    case BUTTON_EVENT_LONG:
        printf("[ボタン] 長押し → ペアリング情報を消去\n");
        hog_host_erase_bondings();
        break;
    default:
        break;
    }

    // ボタンを5秒押し続けたら（ペアリング情報を消したら）、離すまでLED 1・2を両方速く点滅させる
    bool long_held = button_held_ms(&button, now) >= LONG_PRESS_MS;
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        leds[i].override_active = long_held;
        leds[i].override_pattern = LED_PATTERN_BLINK_FAST;
        led_update(&leds[i], now);
    }

    // 本体LED：長押し中 → 接続処理中 → ペアリング待ち → 台数の表示 の順に優先して示す
    onboard_led_status_t ob = {.long_press = long_held};
    bool any_bonded = false;
    bool all_ready = true;
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        hog_state_t st = hog_host_get_state(i);
        if (st == HOG_STATE_READY) ob.connected++;
        if (st == HOG_STATE_CONNECTING) ob.connecting = true;
        if (st == HOG_STATE_SCANNING) ob.scanning = true;
        if (st == HOG_STATE_OFF || st == HOG_STATE_IDLE) continue;  // Bluetoothの起動前、または空いている枠
        any_bonded = true;
        if (st != HOG_STATE_READY) all_ready = false;
    }
    ob.all_connected = any_bonded && all_ready;
    onboard_led_update(&ob, now);

    btstack_run_loop_set_timer(ts, POLL_INTERVAL_MS);
    btstack_run_loop_add_timer(ts);
}

int main(void) {
    // TinyUSBはアプリ側で直接使うので、stdio（USBシリアル）より先に初期化する
    usb_kbd_init();
    stdio_init_all();

    led_init(&leds[0], PIN_LED1);
    led_init(&leds[1], PIN_LED2);
    button_init(&button, PIN_PAIR_BUTTON, LONG_PRESS_MS, true);  // 本体のBOOTSELボタンも同じボタンとして読む

    // CYW43の初期化（BTstackの初期化とフラッシュ上の保存領域の準備もここで行われる）
    bool cyw43_ok = (cyw43_arch_init() == 0);
    if (cyw43_ok) {
        // 電源IC（スイッチング電源）を、消費電流が少ないときも通常の動作（PWM）に固定する。
        // 省電力の動作（PFM）のままだと、LEDのPWMやBLEの無線で負荷が揺れたときに、
        // コイルやコンデンサが耳に聞こえる高い音で鳴る（#24）。待機中の消費電流は数mA増える
        cyw43_arch_gpio_put(CYW43_WL_GPIO_SMPS_PIN, true);
        onboard_led_init();
    }

    // USBシリアルが開かれるまで最大3秒待つ（起動直後のログを見落とさないため）。
    // 待っている間もUSBの処理を回さないと、PCに認識されない
    for (int i = 0; i < 3000 && !stdio_usb_connected(); i++) {
        usb_kbd_task();
        sleep_ms(1);
    }
    printf("\n==== bt_hid_dongle 手順2：HHKBの入力をそのままUSBキーボードとしてPCへ流す ====\n");
    if (!cyw43_ok) {
        printf("[エラー] CYW43の初期化に失敗しました\n");
        while (true) {
            usb_kbd_task();
            sleep_ms(1);
        }
    }

#if WANT_HCI_DUMP
    // BTstackのログは出すが、パケットの中身（周りの機器の広告など）は出さない
    hci_dump_enable_packet_log(false);
#endif

    hog_host_init(on_keyboard, on_hog_state, on_passkey);
    print_help();

    btstack_run_loop_set_timer_handler(&poll_timer, poll_handler);
    btstack_run_loop_set_timer(&poll_timer, POLL_INTERVAL_MS);
    btstack_run_loop_add_timer(&poll_timer);

    hog_host_start();

    // メインループ：BTstack（async_context）の処理と、USBの処理を交互に回す。
    // btstack_run_loop_execute() は使わない（USBの処理を回せないため）
    async_context_t *ctx = cyw43_arch_async_context();
    while (true) {
        async_context_poll(ctx);
        usb_kbd_task();
        async_context_wait_for_work_ms(ctx, 1);
    }
    return 0;
}
