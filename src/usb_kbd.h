#pragma once

#include <stdint.h>
#include <stdbool.h>

// USB HIDキーボードとしてPCにレポートを送る

// TinyUSBを初期化する（stdio_init_all() より前に呼ぶ）
void usb_kbd_init(void);

// 送るレポートをキューに積む（修飾キー1バイト＋キー最大6個。ブートプロトコルと同じ形）
void usb_kbd_send(uint8_t modifiers, const uint8_t keys[6]);

// usb_kbd_send と同じだが、ひとつ前のレポートを送ってから gap_ms 以上たってから送る。
// ドングル自身が文字を打ち込むとき（ペアリングのパスキーなど）に使う。速すぎるとPC側が取りこぼすため
void usb_kbd_send_after(uint8_t modifiers, const uint8_t keys[6], uint16_t gap_ms);

// キューにあと何個積めるか
int usb_kbd_free_slots(void);

// メインループから頻繁に呼ぶ（TinyUSBの処理と、キューにあるレポートの送信）
void usb_kbd_task(void);

// PCがキーボードとして認識しているか
bool usb_kbd_mounted(void);
