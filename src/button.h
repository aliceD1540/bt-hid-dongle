#pragma once

#include "pico/types.h"

// チャタリング除去と、1回押し・2回押し・長押しの判定をするボタン
// （プルアップでつなぎ、押すとLOWになるボタンを想定）
// use_bootsel を true にすると、本体のBOOTSELボタンも同じボタンとして読む（どちらを押しても同じ。
// 両方の入力をORしてから判定するので、外付けのボタンとBOOTSELボタンを混ぜて2回押ししても2回押しになる）
//
// 2回押しの判定のため、1回押しは「離してから BUTTON_DOUBLE_PRESS_MS のあいだ次の押下がなかった」ときに出る
// （1回押しの反応は、その分だけ遅れる）

#define BUTTON_DOUBLE_PRESS_MS 400

typedef enum {
    BUTTON_EVENT_NONE = 0,
    BUTTON_EVENT_PRESSED,     // 押した瞬間
    BUTTON_EVENT_SINGLE,      // 短く1回押した（離してから BUTTON_DOUBLE_PRESS_MS 待っても次が来なかった）
    BUTTON_EVENT_DOUBLE,      // 短く2回押した（2回目を離したときに出る）
    BUTTON_EVENT_LONG,        // 押したまま長押しの時間に届いた（離すのを待たずに出る）
    BUTTON_EVENT_RELEASED,    // 長押しのあとで離した
} button_event_t;

typedef struct {
    uint     pin;
    uint32_t long_press_ms;
    bool     use_bootsel;     // 本体のBOOTSELボタンも読む
    // 内部状態
    bool     raw_pressed;
    bool     stable_pressed;
    uint32_t raw_changed_ms;
    uint32_t pressed_at_ms;
    bool     long_fired;
    uint32_t last_held_ms;   // 直前に離したときの押していた時間
    bool     single_pending;  // 短く1回押して離し、2回目を待っているところ
    bool     second_press;    // 2回目を押している
    uint32_t released_at_ms;  // 1回目を離した時刻
} button_t;

void button_init(button_t *b, uint pin, uint32_t long_press_ms, bool use_bootsel);

// 一定の間隔（数ミリ秒ごと）で呼ぶ。1回の呼び出しで返すイベントは1つ
button_event_t button_poll(button_t *b, uint32_t now_ms);

// 生の入力の状態（チャタリング除去なし）。外付けのボタンかBOOTSELボタンが押されていればtrue
bool button_raw_pressed(const button_t *b);

// 押している時間（押していなければ0）
uint32_t button_held_ms(const button_t *b, uint32_t now_ms);
