#include "led.h"

#include "hardware/gpio.h"
#include "hardware/pwm.h"

// PWMの1周期のカウント数。システムクロック150MHz・分周なしで約15kHz（ちらつきは見えない）
#define LED_PWM_WRAP 9999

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
    pwm_init(slice, &cfg, true);  // LED 1・2は同じスライスなので、2回目の初期化も同じ設定になる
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
    case LED_PATTERN_OFF:
    default:                     level = 0; break;
    }

    // 見た目の明るさはデューティ比に比例しないので、2乗してデューティ比にする。
    // LED_LEVEL_MAX のときは周期より大きい値になり、ずっとHIGH（全点灯）になる
    pwm_set_gpio_level(led->pin, (uint16_t)(level * level / 100));
}
