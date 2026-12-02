#include "usb_kbd.h"

#include <stdio.h>
#include <string.h>

#include "pico/time.h"
#include "tusb.h"

#include "event_log.h"

// 送信待ちのレポート。キーを押してすぐ離したときに、押したレポートが上書きされて消えないようにキューにする
#define QUEUE_SIZE 32

typedef struct {
    uint8_t  modifiers;
    uint8_t  keys[6];
    uint16_t gap_ms;  // ひとつ前のレポートを送ってから、これだけたつまで送らない
} kbd_report_t;

static kbd_report_t queue[QUEUE_SIZE];
static uint8_t q_head = 0, q_tail = 0;  // head＝次に送る位置、tail＝次に積む位置
static absolute_time_t last_sent;       // 最後にレポートを送った時刻

static bool queue_empty(void) {
    return q_head == q_tail;
}

void usb_kbd_init(void) {
    tusb_init();
}

int usb_kbd_free_slots(void) {
    int used = (q_tail + QUEUE_SIZE - q_head) % QUEUE_SIZE;
    return QUEUE_SIZE - 1 - used;  // 1つは空けておく（head == tail で空を表すため）
}

void usb_kbd_send(uint8_t modifiers, const uint8_t keys[6]) {
    usb_kbd_send_after(modifiers, keys, 0);
}

void usb_kbd_send_after(uint8_t modifiers, const uint8_t keys[6], uint16_t gap_ms) {
    uint8_t next = (uint8_t)((q_tail + 1) % QUEUE_SIZE);
    if (next == q_head) {
        // あふれたら最後に積んだものを最新の状態で上書きする（押されているキーの最終状態は正しく伝わる）
        next = q_tail;
        q_tail = (uint8_t)((q_tail + QUEUE_SIZE - 1) % QUEUE_SIZE);
        printf("[USB] Send queue overflow\n");
    }
    queue[q_tail].modifiers = modifiers;
    memcpy(queue[q_tail].keys, keys, 6);
    queue[q_tail].gap_ms = gap_ms;
    q_tail = next;
}

void usb_kbd_task(void) {
    tud_task();

    if (queue_empty()) return;

    if (tud_suspended()) {
        // PCがスリープ中なら起こす（PC側でリモートウェイクアップが許可されている場合）
        tud_remote_wakeup();
        return;
    }
    if (!tud_hid_ready()) return;

    kbd_report_t *r = &queue[q_head];
    if (r->gap_ms && absolute_time_diff_us(last_sent, get_absolute_time()) < (int64_t)r->gap_ms * 1000) return;
    if (tud_hid_keyboard_report(0, r->modifiers, r->keys)) {
        last_sent = get_absolute_time();
        q_head = (uint8_t)((q_head + 1) % QUEUE_SIZE);
    }
}

bool usb_kbd_mounted(void) {
    return tud_mounted();
}

// ---- TinyUSBのコールバック ----

void tud_mount_cb(void) {
    printf("[USB] Mounted by the PC\n");
    event_log_add(EV_USB_MOUNTED, -1, 0, 0);
}

void tud_umount_cb(void) {
    printf("[USB] Unmounted by the PC\n");
    event_log_add(EV_USB_UNMOUNTED, -1, 0, 0);
}

// PCからのレポートの要求（使わない）
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen) {
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

// PCからのレポート（キーボードのLEDの状態：NumLock・CapsLockなど）
void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           const uint8_t *buffer, uint16_t bufsize) {
    (void)instance;
    (void)report_id;
    if (report_type == HID_REPORT_TYPE_OUTPUT && bufsize >= 1) {
        printf("[USB] LED state from the PC: %02X (NumLock=%d CapsLock=%d)\n", buffer[0],
               (buffer[0] & KEYBOARD_LED_NUMLOCK) ? 1 : 0, (buffer[0] & KEYBOARD_LED_CAPSLOCK) ? 1 : 0);
    }
}
