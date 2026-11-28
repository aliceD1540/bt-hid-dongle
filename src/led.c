#include "led.h"

#include "hardware/gpio.h"

void led_init(led_t *led, uint pin) {
    led->pin = pin;
    led->pattern = LED_PATTERN_OFF;
    led->override_active = false;
    led->override_pattern = LED_PATTERN_OFF;
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_OUT);
    gpio_put(pin, false);
}

void led_set_pattern(led_t *led, led_pattern_t pattern) {
    led->pattern = pattern;
}

void led_update(led_t *led, uint32_t now_ms) {
    bool on;
    switch (led->override_active ? led->override_pattern : led->pattern) {
    case LED_PATTERN_ON:         on = true; break;
    case LED_PATTERN_BLINK_SLOW: on = (now_ms / 500) % 2 == 0; break;
    case LED_PATTERN_BLINK_FAST: on = (now_ms / 100) % 2 == 0; break;
    case LED_PATTERN_OFF:
    default:                     on = false; break;
    }
    gpio_put(led->pin, on);
}
