#include "button.h"

#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/structs/ioqspi.h"
#include "hardware/structs/sio.h"

#define DEBOUNCE_MS 20

// 本体のBOOTSELボタンを読む（pico-examples の picoboard/button と同じ方法）。
// BOOTSELボタンはフラッシュのCS（チップセレクト）ピンにつながっていて、CSピンの出力を一時的に止めて
// ピンの電圧を読むことで、押されているかどうかがわかる。その間（数十µs）はフラッシュが読めないので、
// - この関数はRAMに置く（フラッシュ上のプログラムを実行しない）
// - 割り込みを止める（割り込みの処理はフラッシュ上にあるので、途中で呼ばれると動けなくなる）
// ペアリング情報の保存（TLV、フラッシュへの書き込み）は、BTstackの処理の中で行われる。ボタンの読み取りも
// 同じメインループのタイマー（main.c の poll_handler）から呼ぶので、両方が同時に動くことはない。
// また、割り込みを止めているので、読み取りの途中で割り込みからフラッシュに触れることもない
static bool __no_inline_not_in_flash_func(bootsel_pressed)(void) {
    const uint CS_PIN_INDEX = 1;
    uint32_t flags = save_and_disable_interrupts();

    // CSピンの出力を止める（ボタンが押されていなければ、プルアップでHIGHになる）
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_LOW << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);

    // ピンの電圧が落ち着くまで少し待つ（sleep_us などはフラッシュ上にあるので使えない）
    for (volatile int i = 0; i < 1000; ++i) {
    }

#if PICO_RP2040
    const uint32_t cs_bit = 1u << 1;
#else
    const uint32_t cs_bit = SIO_GPIO_HI_IN_QSPI_CSN_BITS;
#endif
    bool pressed = !(sio_hw->gpio_hi_in & cs_bit);  // 押すとLOW

    // CSピンを元に戻す
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_NORMAL << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);

    restore_interrupts(flags);
    return pressed;
}

void button_init(button_t *b, uint pin, uint32_t long_press_ms, bool use_bootsel) {
    b->pin = pin;
    b->long_press_ms = long_press_ms;
    b->use_bootsel = use_bootsel;
    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);

    b->raw_pressed = button_raw_pressed(b);
    // 起動時の状態をそのまま安定状態とする（押しっぱなしで起動してもPRESSEDは出さない）
    b->stable_pressed = b->raw_pressed;
    b->raw_changed_ms = 0;
    b->pressed_at_ms = 0;
    b->long_fired = b->stable_pressed;  // 押しっぱなし起動では長押しを出さない
    b->last_held_ms = 0;
    b->single_pending = false;
    b->second_press = false;
    b->released_at_ms = 0;
}

bool button_raw_pressed(const button_t *b) {
    if (!gpio_get(b->pin)) return true;  // 外付けのボタン（押すとLOW）
    return b->use_bootsel && bootsel_pressed();
}

button_event_t button_poll(button_t *b, uint32_t now_ms) {
    bool raw = button_raw_pressed(b);
    if (raw != b->raw_pressed) {
        b->raw_pressed = raw;
        b->raw_changed_ms = now_ms;
    }

    // 生の状態が一定時間変わらなければ、安定状態として採用する
    if (b->raw_pressed != b->stable_pressed &&
        (now_ms - b->raw_changed_ms) >= DEBOUNCE_MS) {
        b->stable_pressed = b->raw_pressed;
        if (b->stable_pressed) {
            b->pressed_at_ms = now_ms;
            b->long_fired = false;
            // 1回目のあと、待っている間に押した → 2回目
            if (b->single_pending) {
                b->single_pending = false;
                b->second_press = true;
            }
            return BUTTON_EVENT_PRESSED;
        }
        b->last_held_ms = now_ms - b->pressed_at_ms;
        if (b->long_fired) {
            b->second_press = false;
            return BUTTON_EVENT_RELEASED;
        }
        if (b->second_press) {
            b->second_press = false;
            return BUTTON_EVENT_DOUBLE;
        }
        // 1回目を離した。2回目が来るかどうか待つ
        b->single_pending = true;
        b->released_at_ms = now_ms;
        return BUTTON_EVENT_NONE;
    }

    // 1回目を離してから一定時間、次の押下がなければ1回押しと決める
    if (b->single_pending && !b->stable_pressed &&
        (now_ms - b->released_at_ms) >= BUTTON_DOUBLE_PRESS_MS) {
        b->single_pending = false;
        return BUTTON_EVENT_SINGLE;
    }

    if (b->stable_pressed && !b->long_fired &&
        (now_ms - b->pressed_at_ms) >= b->long_press_ms) {
        // 長押し（2回目を押したまま長押しになった場合も、長押しとして扱う）
        b->long_fired = true;
        b->second_press = false;
        return BUTTON_EVENT_LONG;
    }
    return BUTTON_EVENT_NONE;
}

uint32_t button_held_ms(const button_t *b, uint32_t now_ms) {
    return b->stable_pressed ? (now_ms - b->pressed_at_ms) : 0;
}
