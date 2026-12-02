#include "led.h"

#include "hardware/gpio.h"
#include "hardware/pwm.h"

// PWMの1周期のカウント数。システムクロック150MHz・分周なしで37.5kHz。
// 15kHz（9999）では、暗くしているときにPWMの音がかすかに聞こえたので、耳に聞こえない範囲まで上げた（#26）
#define LED_PWM_WRAP 3999

void led_init(led_t *led, uint pin) {
    led->pin = pin;
    led->pattern = LED_PATTERN_OFF;
    led->override_active = false;
    led->override_pattern = LED_PATTERN_OFF;
    led->bright_until_ms = 0;

    gpio_set_function(pin, GPIO_FUNC_PWM);
    uint slice = pwm_gpio_to_slice_num(pin);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_clkdiv(&cfg, 1.0f);
    pwm_config_set_wrap(&cfg, LED_PWM_WRAP);
    pwm_set_gpio_level(pin, 0);
    pwm_init(slice, &cfg, true);  // LED 1（GP16）はスライス0、LED 2（GP19）はスライス1。どちらも同じ設定にする
}

void led_set_pattern(led_t *led, led_pattern_t pattern) {
    led->pattern = pattern;
}

void led_wake(led_t *led, uint32_t now_ms) {
    led->bright_until_ms = now_ms + LED_BRIGHT_HOLD_MS;
}

// 点灯しているときの明るさ（0〜LED_LEVEL_MAX）。明るく点ける時間が過ぎたら、だんだん暗くする
static uint32_t steady_level(const led_t *led, uint32_t now_ms) {
    if ((int32_t)(now_ms - led->bright_until_ms) < 0) return LED_LEVEL_MAX;
    uint32_t elapsed = now_ms - led->bright_until_ms;
    if (elapsed >= LED_FADE_MS) return LED_DIM_LEVEL;
    return LED_LEVEL_MAX - (LED_LEVEL_MAX - LED_DIM_LEVEL) * elapsed / LED_FADE_MS;
}

void led_update(led_t *led, uint32_t now_ms) {
    uint32_t level;
    switch (led->override_active ? led->override_pattern : led->pattern) {
    case LED_PATTERN_ON:         level = steady_level(led, now_ms); break;
    case LED_PATTERN_BLINK_SLOW: level = (now_ms / 500) % 2 == 0 ? LED_LEVEL_MAX : 0; break;
    case LED_PATTERN_BLINK_FAST: level = (now_ms / 100) % 2 == 0 ? LED_LEVEL_MAX : 0; break;
    case LED_PATTERN_BLINK_DOUBLE: {
        uint32_t t = now_ms % 1000;  // 0〜99と200〜299のとき点灯
        level = (t < 100 || (t >= 200 && t < 300)) ? LED_LEVEL_MAX : 0;
        break;
    }
    case LED_PATTERN_OFF:
    default:                     level = 0; break;
    }

    // 見た目の明るさはデューティ比に比例しないので、2乗してデューティ比にする。
    // LED_LEVEL_MAX のときは LED_PWM_WRAP + 1（カウンタの最大値より大きい値）になり、ずっとHIGH（全点灯）になる
    uint32_t duty = (uint32_t)((uint64_t)level * level * (LED_PWM_WRAP + 1) / ((uint64_t)LED_LEVEL_MAX * LED_LEVEL_MAX));
    pwm_set_gpio_level(led->pin, (uint16_t)duty);
}

// ---- 点灯と消灯の長さを並べた列の再生 ----

void led_seq_init(led_seq_t *s) {
    s->steps = NULL;
    s->n = 0;
    s->idx = 0;
    s->step_start_ms = 0;
    s->cycles = 0;
    s->next_pending = false;
    s->next_steps = NULL;
    s->next_n = 0;
}

void led_seq_play(led_seq_t *s, const uint16_t *steps, int n, uint32_t now_ms) {
    s->steps = steps;
    s->n = steps ? n : 0;
    s->idx = 0;
    s->step_start_ms = now_ms;
    s->cycles = 0;
    s->next_pending = false;
}

void led_seq_play_next_cycle(led_seq_t *s, const uint16_t *steps, int n, uint32_t now_ms) {
    if (s->n == 0) {
        led_seq_play(s, steps, n, now_ms);
        return;
    }
    if (steps == s->steps) {
        s->next_pending = false;  // いま再生している列に戻すなら、切り替えは要らない
        return;
    }
    s->next_pending = true;
    s->next_steps = steps;
    s->next_n = steps ? n : 0;
}

bool led_seq_update(led_seq_t *s, uint32_t now_ms) {
    if (s->n == 0) return false;
    // しばらく呼ばれなかったときに、追いつくまで何周も回らないように（ふだんは起きない）
    if (now_ms - s->step_start_ms > 10000) s->step_start_ms = now_ms;
    while (now_ms - s->step_start_ms >= s->steps[s->idx]) {
        s->step_start_ms += s->steps[s->idx];
        if (++s->idx < s->n) continue;
        // 列の終わり。頭に戻る（切り替えを待っていれば、ここで切り替える）
        s->idx = 0;
        s->cycles++;
        if (s->next_pending) {
            s->next_pending = false;
            s->steps = s->next_steps;
            s->n = s->next_n;
            s->cycles = 0;
            if (s->n == 0) return false;
        }
    }
    return (s->idx % 2) == 0;  // 偶数番目の区間が点灯
}
