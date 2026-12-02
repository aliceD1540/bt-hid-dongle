#include "onboard_led.h"

#include "pico/cyw43_arch.h"

#include "led.h"

#ifndef ONBOARD_LED_STATUS
#define ONBOARD_LED_STATUS 1
#endif

#if ONBOARD_LED_STATUS

typedef enum {
    MODE_NONE,        // まだ何も表示していない（起動直後）
    MODE_COUNT,       // 台数の表示（時間切れのあとは消灯）
    MODE_SCANNING,    // ペアリング待ち
    MODE_NEED_REPAIR, // ペアリングし直しが必要なキーボードがある
    MODE_CONNECTING,  // 接続処理中・パスキーの入力待ち
    MODE_LONG_PRESS,  // ボタンの長押し中
} ob_mode_t;

#define COUNT_LONG_ON_MS     600   // 長い点灯（区切り）
#define COUNT_GAP_MS         300   // 区切りのあとの消灯
#define COUNT_SHORT_ON_MS    120   // 短い点灯（台数の分）
#define COUNT_SHORT_OFF_MS   250   // 短い点灯の間の消灯
#define COUNT_END_OFF_MS     1500  // 周期の終わりの消灯（ほかのどの消灯よりも長くする）

static const uint16_t seq_count0[] = {COUNT_LONG_ON_MS, COUNT_END_OFF_MS};
static const uint16_t seq_count1[] = {COUNT_LONG_ON_MS, COUNT_GAP_MS,
                                      COUNT_SHORT_ON_MS, COUNT_END_OFF_MS};
static const uint16_t seq_count2[] = {COUNT_LONG_ON_MS, COUNT_GAP_MS,
                                      COUNT_SHORT_ON_MS, COUNT_SHORT_OFF_MS,
                                      COUNT_SHORT_ON_MS, COUNT_END_OFF_MS};
static const uint16_t seq_scanning[]   = {500, 500};
static const uint16_t seq_connecting[] = {100, 100};
static const uint16_t seq_need_repair[] = {100, 100, 100, 700};
static const uint16_t seq_long_press[] = {50, 50};  // 接続処理中の点滅と2倍の差をつける

#define SEQ(a) (a), (int)(sizeof(a) / sizeof((a)[0]))

static led_seq_t seq;
static ob_mode_t mode = MODE_NONE;
static int shown_count = -1;        // 表示している（または周期の終わりで切り替える予定の）台数
static bool count_active = false;   // 台数を表示している（falseなら時間切れなどで消している）
static uint32_t count_started_ms;   // 台数の表示を始めた（再開した）時刻。時間切れはここから数える
static bool lit = false;            // 本体LEDにいま送ってある状態

static void count_steps(int count, const uint16_t **steps, int *n) {
    if (count <= 0) {
        *steps = seq_count0; *n = 2;
    } else if (count == 1) {
        *steps = seq_count1; *n = 4;
    } else {
        *steps = seq_count2; *n = 6;
    }
}

// 台数の表示を頭から始める
static void start_count(int count, uint32_t now_ms) {
    const uint16_t *steps;
    int n;
    count_steps(count, &steps, &n);
    shown_count = count;
    count_active = true;
    count_started_ms = now_ms;
    led_seq_play(&seq, steps, n, now_ms);
}

void onboard_led_init(void) {
    led_seq_init(&seq);
    lit = false;
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);
}

void onboard_led_update(const onboard_led_status_t *st, uint32_t now_ms) {
    ob_mode_t m = st->long_press ? MODE_LONG_PRESS
             : st->connecting ? MODE_CONNECTING
             : st->scanning   ? MODE_SCANNING
             : st->need_repair ? MODE_NEED_REPAIR
             :                  MODE_COUNT;

    if (m != mode) {
        mode = m;
        switch (m) {
        case MODE_LONG_PRESS: led_seq_play(&seq, SEQ(seq_long_press), now_ms); break;
        case MODE_CONNECTING: led_seq_play(&seq, SEQ(seq_connecting), now_ms); break;
        case MODE_SCANNING:   led_seq_play(&seq, SEQ(seq_scanning), now_ms); break;
        case MODE_NEED_REPAIR: led_seq_play(&seq, SEQ(seq_need_repair), now_ms); break;
        default:
            // ほかの表示から戻ったときは、台数の表示を頭から始める（3分も数え直す）
            start_count(st->connected, now_ms);
            break;
        }
    } else if (m == MODE_COUNT) {
        if (st->connected != shown_count) {
            // 台数が変わった：表示を再開する（3分も数え直す）。表示中なら、回数を読み違えないように、
            // いまの周期が終わってから新しい台数に切り替える
            if (count_active) {
                const uint16_t *steps;
                int n;
                count_steps(st->connected, &steps, &n);
                shown_count = st->connected;
                count_started_ms = now_ms;
                led_seq_play_next_cycle(&seq, steps, n, now_ms);
            } else {
                start_count(st->connected, now_ms);
            }
        }
        // 消すタイミング：全部つながって何周か表示した、または時間切れ
        // （切り替え待ちの間は、新しい台数をまだ見せていないので消さない）
        if (count_active && !seq.next_pending &&
            ((st->all_connected && seq.cycles >= ONBOARD_LED_SETTLED_CYCLES) ||
             now_ms - count_started_ms >= ONBOARD_LED_TIMEOUT_MS)) {
            count_active = false;
            led_seq_play(&seq, NULL, 0, now_ms);
        }
    }

    // 本体LEDは、点灯・消灯のたびにCYW43（無線のチップ）へ命令を送ることになるので、切り替えのときだけ送る
    bool on = led_seq_update(&seq, now_ms);
    if (on != lit) {
        lit = on;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
    }
}

void onboard_led_wake(uint32_t now_ms) {
    // 台数の表示のときだけ意味がある（ほかの表示から台数の表示に戻るときは、もともと頭から始める）
    if (mode != MODE_COUNT) return;
    if (count_active) {
        count_started_ms = now_ms;  // 表示はそのまま続け、3分と周の数を数え直す
        seq.cycles = 0;
    } else {
        start_count(shown_count, now_ms);
    }
}

#else  // ONBOARD_LED_STATUS

// 本体LEDを使わない構成（外付けのLEDだけで状態を示す）。本体LEDはずっと消しておく
void onboard_led_init(void) {
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, false);
}

void onboard_led_update(const onboard_led_status_t *st, uint32_t now_ms) {
    (void)st;
    (void)now_ms;
}

void onboard_led_wake(uint32_t now_ms) {
    (void)now_ms;
}

#endif  // ONBOARD_LED_STATUS
