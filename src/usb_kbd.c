#include "usb_kbd.h"

#include <stdio.h>
#include <string.h>

#include "tusb.h"

// 送信待ちのレポート。キーを押してすぐ離したときに、押したレポートが上書きされて消えないようにキューにする
#define QUEUE_SIZE 32

typedef struct {
    uint8_t modifiers;
    uint8_t keys[6];
} kbd_report_t;

static kbd_report_t queue[QUEUE_SIZE];
static uint8_t q_head = 0, q_tail = 0;  // head＝次に送る位置、tail＝次に積む位置

static bool queue_empty(void) {
    return q_head == q_tail;
}

void usb_kbd_init(void) {
    tusb_init();
}

void usb_kbd_send(uint8_t modifiers, const uint8_t keys[6]) {
    uint8_t next = (uint8_t)((q_tail + 1) % QUEUE_SIZE);
    if (next == q_head) {
        // あふれたら最後に積んだものを最新の状態で上書きする（押されているキーの最終状態は正しく伝わる）
        next = q_tail;
        q_tail = (uint8_t)((q_tail + QUEUE_SIZE - 1) % QUEUE_SIZE);
        printf("[USB] 送信待ちがあふれました\n");
    }
    queue[q_tail].modifiers = modifiers;
    memcpy(queue[q_tail].keys, keys, 6);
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
    if (tud_hid_keyboard_report(0, r->modifiers, r->keys)) {
        q_head = (uint8_t)((q_head + 1) % QUEUE_SIZE);
    }
}

bool usb_kbd_mounted(void) {
    return tud_mounted();
}

// ---- TinyUSBのコールバック ----

void tud_mount_cb(void) {
    printf("[USB] PCに認識されました\n");
}

void tud_umount_cb(void) {
    printf("[USB] PCから切り離されました\n");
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
        printf("[USB] PCからLEDの状態：%02X（NumLock=%d CapsLock=%d）\n", buffer[0],
               (buffer[0] & KEYBOARD_LED_NUMLOCK) ? 1 : 0, (buffer[0] & KEYBOARD_LED_CAPSLOCK) ? 1 : 0);
    }
}
