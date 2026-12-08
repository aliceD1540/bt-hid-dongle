#include "key_hold.h"

#include <string.h>

typedef struct {
    uint8_t  key;         // HIDのキー番号（0 = 空き）
    bool     timed_out;   // 時間切れにした（本当に離されるまでPCに送らない）
    uint32_t pressed_ms;  // 押した時刻
} held_key_t;

static held_key_t held[HOG_MAX_KEYBOARDS][6];
static bool enabled = false;

void key_hold_init(bool on) {
    memset(held, 0, sizeof(held));
    enabled = on;
}

// オフにしても、すでに時間切れにしたキーは、離されるまで送らないままにする
// （オフにした瞬間に、また押された扱いになって文字が入らないように）
void key_hold_set_enabled(bool on) {
    enabled = on;
}

bool key_hold_enabled(void) {
    return enabled;
}

// 時間切れにしないキー（カーソルを動かすだけのキー）
static bool is_exempt(uint8_t key) {
    switch (key) {
    case 0x4A:  // Home
    case 0x4B:  // PageUp
    case 0x4D:  // End
    case 0x4E:  // PageDown
    case 0x4F:  // Right
    case 0x50:  // Left
    case 0x51:  // Down
    case 0x52:  // Up
        return true;
    default:
        // 0x01〜0x03（押しすぎなどのエラー）と、キーの欄に入った修飾キー（0xE0〜0xE7）も対象外
        return key < 0x04 || (key >= 0xE0 && key <= 0xE7);
    }
}

static bool report_has(const hog_keyboard_report_t *r, uint8_t key) {
    for (int k = 0; k < 6; k++) {
        if (r->keys[k] == key) return true;
    }
    return false;
}

void key_hold_update(int slot, const hog_keyboard_report_t *r, uint32_t now_ms) {
    if (slot < 0 || slot >= HOG_MAX_KEYBOARDS) return;
    held_key_t *h = held[slot];
    // 離されたキーを消す（時間切れにしたキーも、ここで初めて元に戻る）
    for (int j = 0; j < 6; j++) {
        if (h[j].key && !report_has(r, h[j].key)) memset(&h[j], 0, sizeof(h[j]));
    }
    // 新しく押されたキーの時刻を覚える。押したままのキーは、時刻を変えない
    // （同じ内容のレポートが2回届くことがあるので、レポートが届くたびに数え直さない）
    for (int k = 0; k < 6; k++) {
        uint8_t key = r->keys[k];
        if (key == 0) continue;
        bool known = false;
        int empty = -1;
        for (int j = 0; j < 6; j++) {
            if (h[j].key == key) known = true;
            if (h[j].key == 0 && empty < 0) empty = j;
        }
        if (!known && empty >= 0) {
            h[empty].key = key;
            h[empty].timed_out = false;
            h[empty].pressed_ms = now_ms;
        }
    }
}

void key_hold_filter(int slot, const hog_keyboard_report_t *in, hog_keyboard_report_t *out) {
    *out = *in;
    if (slot < 0 || slot >= HOG_MAX_KEYBOARDS) return;
    for (int j = 0; j < 6; j++) {
        if (!held[slot][j].timed_out) continue;
        for (int k = 0; k < 6; k++) {
            if (out->keys[k] == held[slot][j].key) out->keys[k] = 0;
        }
    }
}

bool key_hold_poll(uint32_t now_ms) {
    if (!enabled) return false;
    bool changed = false;
    for (int s = 0; s < HOG_MAX_KEYBOARDS; s++) {
        for (int j = 0; j < 6; j++) {
            held_key_t *h = &held[s][j];
            if (h->key == 0 || h->timed_out || is_exempt(h->key)) continue;
            if (now_ms - h->pressed_ms >= KEY_HOLD_TIMEOUT_MS) {
                h->timed_out = true;
                changed = true;
            }
        }
    }
    return changed;
}
