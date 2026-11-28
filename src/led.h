#pragma once

#include "pico/types.h"

// LEDの点灯パターン（接続状態の表示用）
typedef enum {
    LED_PATTERN_OFF,
    LED_PATTERN_ON,
    LED_PATTERN_BLINK_SLOW,  // 0.5秒ごとに点滅：ペアリング待ち
    LED_PATTERN_BLINK_FAST,  // 0.1秒ごとに点滅：接続処理中
} led_pattern_t;

typedef struct {
    uint          pin;
    led_pattern_t pattern;
    bool          override_active;   // trueの間は pattern の代わりに override_pattern で光らせる
    led_pattern_t override_pattern;  // （ボタンの長押しを知らせるときなど）
} led_t;

void led_init(led_t *led, uint pin);
void led_set_pattern(led_t *led, led_pattern_t pattern);
// 定期的に呼んでGPIOに反映する
void led_update(led_t *led, uint32_t now_ms);
