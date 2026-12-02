#pragma once

#include "pico/types.h"

// 本体のLED（CYW43につながっている）で状態を示す。外付けのLEDがなくても状態がわかるように。
//
// 表示（上ほど優先）
//   ボタンの5秒の長押し中（離すまで）      ：とても速い点滅（50ms点灯・50ms消灯）
//   接続処理中・パスキーの入力待ち         ：速い点滅（100ms点灯・100ms消灯）
//   ペアリング待ち                         ：ゆっくりした点滅（500ms点灯・500ms消灯）
//   ペアリングし直しが必要なキーボードがある：2回ずつの点滅（100ms点灯・100ms消灯・100ms点灯・700ms消灯）
//     キーボード側に鍵がなく、自動では再接続しない状態。ボタンの2回押しでペアリングし直すまで続ける（時間切れなし）
//   通常                                   ：台数の表示（長い点灯のあとに、つながっている台数の分だけ短く点灯）
//     0台＝ピー、1台＝ピー・ピッ、2台＝ピー・ピッ・ピッ
//
// 台数の表示は、ペアリング済みのキーボードが全部つながったら ONBOARD_LED_SETTLED_CYCLES 周表示してから消し、
// 全部つながっていなくても ONBOARD_LED_TIMEOUT_MS で消す。台数が変わったときと、ボタンの1回押しで表示を再開する
//
// CMakeのオプション ONBOARD_LED_STATUS=OFF でビルドすると、本体LEDは使わない（ずっと消灯）

#define ONBOARD_LED_TIMEOUT_MS      (3 * 60 * 1000)  // 台数の表示を消すまでの時間
#define ONBOARD_LED_SETTLED_CYCLES  3                // 全部つながったときに、消すまでに表示する周の数

typedef struct {
    int  connected;       // つながっている台数
    bool all_connected;   // ペアリング済みのキーボードが（1台以上あって）全部つながっている
    bool connecting;      // 接続処理中・パスキーの入力待ちのキーボードがある
    bool scanning;        // ペアリング待ち
    bool need_repair;     // ペアリングし直しが必要なキーボードがある
    bool long_press;      // ボタンを長押ししている（ペアリング情報の消去）
} onboard_led_status_t;

// CYW43の初期化のあとに呼ぶ
void onboard_led_init(void);
// 定期的に呼ぶ
void onboard_led_update(const onboard_led_status_t *st, uint32_t now_ms);
// 台数の表示を再開する（ボタンの1回押し）
void onboard_led_wake(uint32_t now_ms);
