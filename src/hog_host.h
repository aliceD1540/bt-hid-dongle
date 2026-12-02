#pragma once

#include <stdint.h>
#include <stdbool.h>

// BLEのHIDホスト（HID over GATT）。キーボードを最大2台、同時に接続する
// キーボードは「枠」（0＝HHKB #1、1＝HHKB #2）ごとに管理し、ペアリング情報も枠ごとに保存する

#define HOG_MAX_KEYBOARDS 2

typedef enum {
    HOG_STATE_OFF,           // Bluetoothの起動前
    HOG_STATE_IDLE,          // この枠にはペアリング情報がない
    HOG_STATE_SCANNING,      // この枠に入れるキーボードを探している（ペアリング待ち）
    HOG_STATE_WAIT_DEVICE,   // ペアリング済みのキーボードが起きるのを待っている
    HOG_STATE_NEED_REPAIR,   // キーボード側に鍵がない（再暗号化が断られた）。ペアリングし直すまで待たない
    HOG_STATE_CONNECTING,    // 接続・暗号化・サービスの検出をしている
    HOG_STATE_READY,         // 接続済み。キー入力を受け取れる
} hog_state_t;

// キーボードのレポート（ブートプロトコルと同じ形：修飾キー1バイト＋押されているキー最大6個）
typedef struct {
    uint8_t modifiers;
    uint8_t keys[6];
} hog_keyboard_report_t;

typedef void (*hog_keyboard_cb_t)(int slot, const hog_keyboard_report_t *report);
typedef void (*hog_state_cb_t)(int slot, hog_state_t state);
// ペアリングで、キーボードに打ってもらうパスキー（0〜999999。6桁で、上の桁が0のこともある）が決まったとき
typedef void (*hog_passkey_cb_t)(uint32_t passkey);

void hog_host_init(hog_keyboard_cb_t keyboard_cb, hog_state_cb_t state_cb, hog_passkey_cb_t passkey_cb);

// Bluetoothを起動する（ペアリング済みのキーボードは自動で再接続を待つ。1台もなければペアリング待ちになる）
void hog_host_start(void);

// ペアリング待ちを始める（空いている枠、なければつながっていない枠に入れる）
void hog_host_start_pairing(void);

// ペアリング情報をすべて消す（いまの接続も切る）
void hog_host_erase_bondings(void);

hog_state_t hog_host_get_state(int slot);
const char *hog_state_name(hog_state_t state);

// いまの状態を表示する
void hog_host_print_status(void);

// 調査用：周りでHIDの広告を出している機器を、接続せずに10秒間一覧表示する
void hog_host_survey(void);

// 受け取ったHIDレポートをそのままログに出すか（調査用。初期値はオフ）
void hog_host_set_report_log(bool enabled);

// ペアリングの条件の表示と切り替え（調査用）
void hog_host_print_security(void);
void hog_host_cycle_io_capability(void);
void hog_host_toggle_mitm(void);
void hog_host_toggle_sc(void);
