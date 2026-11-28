#pragma once

#include <stdint.h>
#include <stdbool.h>

// USB HIDキーボードとしてPCにレポートを送る

// TinyUSBを初期化する（stdio_init_all() より前に呼ぶ）
void usb_kbd_init(void);

// 送るレポートをキューに積む（修飾キー1バイト＋キー最大6個。ブートプロトコルと同じ形）
void usb_kbd_send(uint8_t modifiers, const uint8_t keys[6]);

// メインループから頻繁に呼ぶ（TinyUSBの処理と、キューにあるレポートの送信）
void usb_kbd_task(void);

// PCがキーボードとして認識しているか
bool usb_kbd_mounted(void);
