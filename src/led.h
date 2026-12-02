#pragma once

#include <stddef.h>

#include "pico/types.h"

// LEDの点灯パターン（接続状態の表示用）
typedef enum {
    LED_PATTERN_OFF,
    LED_PATTERN_ON,
    LED_PATTERN_BLINK_SLOW,  // 0.5秒ごとに点滅：ペアリング待ち
    LED_PATTERN_BLINK_FAST,  // 0.1秒ごとに点滅：接続処理中
    LED_PATTERN_BLINK_DOUBLE,// 2回ずつ点滅（0.1秒点灯・0.1秒消灯・0.1秒点灯・0.7秒消灯）：ペアリングし直しが必要
} led_pattern_t;

// 明るさ（PWMで変える）
// 点灯のまま落ち着いている間は暗くする。led_wake() を呼ぶと（接続状況が変わったときやボタンの1回押しのとき）、
// LED_BRIGHT_HOLD_MS の間だけ明るく点け、そのあと LED_FADE_MS かけて LED_DIM_LEVEL まで暗くする。
// 点滅（ペアリング待ち・接続処理中・長押し中）はいつも明るく光らせる
#define LED_LEVEL_MAX      1000  // 明るさの段階（見た目の明るさ。PWMのデューティ比は2乗で決める）
#define LED_DIM_LEVEL      250   // 落ち着いたときの明るさ（LED_LEVEL_MAX に対して。デューティ比で約6%）
#define LED_BRIGHT_HOLD_MS 3000  // 状態が変わってから明るく点けておく時間
#define LED_FADE_MS        1000  // 明るい状態から暗い状態に変わるまでの時間

typedef struct {
    uint          pin;
    led_pattern_t pattern;
    bool          override_active;   // trueの間は pattern の代わりに override_pattern で光らせる
    led_pattern_t override_pattern;  // （ボタンの長押しを知らせるときなど）
    uint32_t      bright_until_ms;   // この時刻までは明るく点ける（そのあと暗くしていく）
} led_t;

void led_init(led_t *led, uint pin);
void led_set_pattern(led_t *led, led_pattern_t pattern);
// しばらく明るく点ける（接続状況が変わったときや、1回押しで状態を確認したとき）
void led_wake(led_t *led, uint32_t now_ms);
// 定期的に呼んでGPIO（PWM）に反映する
void led_update(led_t *led, uint32_t now_ms);

// ---- 点灯と消灯の長さを並べた列を、順に繰り返し再生する（本体LEDの表示用） ----
//
// steps は「点灯の長さ, 消灯の長さ, 点灯の長さ, 消灯の長さ, …」（ミリ秒。必ず点灯から始め、偶数個にする）。
// 例：{600, 300, 120, 1500} ＝ 600ms点灯 → 300ms消灯 → 120ms点灯 → 1500ms消灯 → 最初に戻る
// steps を NULL（n = 0）にすると消灯したままになる
typedef struct {
    const uint16_t *steps;
    int             n;
    int             idx;            // いま再生している区間
    uint32_t        step_start_ms;  // いまの区間が始まった時刻
    uint32_t        cycles;         // いまの列を最後まで再生した回数
    bool            next_pending;   // 周期の終わりで next_steps に切り替える
    const uint16_t *next_steps;
    int             next_n;
} led_seq_t;

void led_seq_init(led_seq_t *s);
// すぐに、列の頭から再生し直す
void led_seq_play(led_seq_t *s, const uint16_t *steps, int n, uint32_t now_ms);
// いまの周期が終わってから切り替える（周期の途中で表示が変わらないように）。
// 何も再生していなければ、すぐに切り替える
void led_seq_play_next_cycle(led_seq_t *s, const uint16_t *steps, int n, uint32_t now_ms);
// 定期的に呼ぶ。いま点灯しているべきならtrue
bool led_seq_update(led_seq_t *s, uint32_t now_ms);
