#pragma once

#include "pico/types.h"

// チャタリング除去と短押し・長押しの判定をするボタン
// （プルアップでつなぎ、押すとLOWになるボタンを想定）

typedef enum {
    BUTTON_EVENT_NONE = 0,
    BUTTON_EVENT_PRESSED,     // 押した瞬間
    BUTTON_EVENT_SHORT,       // 長押しの時間に届かずに離した（＝短押し）
    BUTTON_EVENT_LONG,        // 押したまま長押しの時間に届いた（離すのを待たずに出る）
    BUTTON_EVENT_RELEASED,    // 長押しのあとで離した
} button_event_t;

typedef struct {
    uint     pin;
    uint32_t long_press_ms;
    // 内部状態
    bool     raw_pressed;
    bool     stable_pressed;
    uint32_t raw_changed_ms;
    uint32_t pressed_at_ms;
    bool     long_fired;
    uint32_t last_held_ms;   // 直前に離したときの押していた時間
} button_t;

void button_init(button_t *b, uint pin, uint32_t long_press_ms);

// 一定の間隔（数ミリ秒ごと）で呼ぶ。1回の呼び出しで返すイベントは1つ
button_event_t button_poll(button_t *b, uint32_t now_ms);

// 生のピンの状態（チャタリング除去なし）。押されていればtrue
bool button_raw_pressed(const button_t *b);

// 押している時間（押していなければ0）
uint32_t button_held_ms(const button_t *b, uint32_t now_ms);
