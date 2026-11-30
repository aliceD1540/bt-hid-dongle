#pragma once

#include <stdbool.h>
#include <stdint.h>

// US配列→JIS配列の変換（CLAUDE.md の「US→JIS変換表」）
//
// 入力は「合成済み」のキーボードの状態（修飾キーはOR、押されているキーは和集合）。
// 変換はキーを押した瞬間に決め、離すまで変えない（途中でShiftを離しても、送るキーが変わらないように）。

#define HID_MOD_LCTRL  0x01
#define HID_MOD_LSHIFT 0x02
#define HID_MOD_LALT   0x04
#define HID_MOD_LGUI   0x08
#define HID_MOD_RCTRL  0x10
#define HID_MOD_RSHIFT 0x20
#define HID_MOD_RALT   0x40
#define HID_MOD_RGUI   0x80
#define HID_MOD_SHIFT  (HID_MOD_LSHIFT | HID_MOD_RSHIFT)

typedef struct {
    uint8_t modifiers;
    uint8_t keys[6];
} hid_kbd_report_t;

// keymap_process が一度に作るレポートの最大数
#define KEYMAP_MAX_OUT 6

// 入力の状態から、PCへ送るレポートを作る。送るレポートの数を返す（out[0] から順に送る）。
// 通常は1つ。新しいキーと同時にShiftが変わるときは、Shiftだけを先に切り替えたものを含めて2つ。
// Altの単独押しでIMEを切り替えるときは、さらにメニュー抑止とIMEキーの分が加わる
int keymap_process(const hid_kbd_report_t *in, hid_kbd_report_t out[KEYMAP_MAX_OUT]);

// IMEの切り替え（左Alt単独＝無変換、右Alt単独＝変換）のオン・オフ
void keymap_set_ime_enabled(bool enabled);
bool keymap_ime_enabled(void);

// 押されているキーの記録を消す（キーボードが切断されたときなど）
void keymap_reset(void);

// 変換のオン・オフ（比較・調査用）
void keymap_set_enabled(bool enabled);
bool keymap_enabled(void);

// 変換のログ（「JIS配列のPCではこう見える」の表示）のオン・オフ。
// 入力した記号がシリアルに出るので、初期値は通常版ではオフ、調査用のビルド（BT_DEBUG_LOG=ON）ではオン
void keymap_set_log(bool enabled);
bool keymap_log_enabled(void);

// ログ用：US配列 / JIS配列（Windowsの日本語106/109キー）で、そのキーが出す文字。文字でなければNULL
const char *keymap_us_char(uint8_t key, bool shift);
const char *keymap_jis_char(uint8_t key, bool shift);
