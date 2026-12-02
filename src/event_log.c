#include "event_log.h"

#include <stdbool.h>
#include <stdio.h>

#include "pico/time.h"

#include "hog_host.h"

typedef struct {
    uint32_t first_ms;  // 最初に起きた時刻（起動からのミリ秒）
    uint32_t last_ms;   // 最後に起きた時刻（同じ出来事が続いたとき）
    uint16_t repeat;    // 続けて起きた回数
    uint8_t  type;
    int8_t   slot;
    uint8_t  a;
    uint8_t  b;
} entry_t;

static entry_t entries[EVENT_LOG_SIZE];
static uint32_t total = 0;  // これまでに記録した件数（上書きしたものも含む）

void event_log_add(event_type_t type, int slot, uint8_t a, uint8_t b) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (total > 0) {
        entry_t *last = &entries[(total - 1) % EVENT_LOG_SIZE];
        if (last->type == type && last->slot == slot && last->a == a && last->b == b) {
            last->last_ms = now;
            if (last->repeat < UINT16_MAX) last->repeat++;
            return;
        }
    }
    entry_t *e = &entries[total % EVENT_LOG_SIZE];
    e->first_ms = now;
    e->last_ms = now;
    e->repeat = 1;
    e->type = (uint8_t)type;
    e->slot = (int8_t)slot;
    e->a = a;
    e->b = b;
    total++;
}

// シリアルにはASCII文字だけを出す
static void print_entry(const entry_t *e) {
    printf("%7lu.%03lu ", (unsigned long)(e->first_ms / 1000), (unsigned long)(e->first_ms % 1000));
    if (e->slot >= 0) {
        printf("#%d ", e->slot + 1);
    } else {
        printf("-- ");
    }
    switch ((event_type_t)e->type) {
    case EV_BT_STARTED:       printf("Bluetooth started"); break;
    case EV_STATE:            printf("state: %s", hog_state_name((hog_state_t)e->a)); break;
    case EV_CONNECTED:        printf("connected (addr ..:%02X:%02X)", e->a, e->b); break;
    case EV_CONNECT_FAILED:   printf("connection failed (status 0x%02X)", e->a); break;
    case EV_UNKNOWN_DEVICE:   printf("unknown device disconnected (addr ..:%02X:%02X)", e->a, e->b); break;
    case EV_DISCONNECTED:     printf("disconnected (reason 0x%02X)", e->a); break;
    case EV_REENC_OK:         printf("re-encrypted (key size %u bytes)", e->a); break;
    case EV_REENC_RETRY:      printf("re-encryption failed (status 0x%02X), will retry", e->a); break;
    case EV_REENC_NEED_PAIR:  printf("re-encryption failed (status 0x%02X), needs pairing again", e->a); break;
    case EV_PAIRING_START:    printf("pairing started"); break;
    case EV_PAIRING_OK:       printf("paired (key size %u bytes)", e->a); break;
    case EV_PAIRING_FAILED:   printf("pairing failed (status 0x%02X, reason 0x%02X)", e->a, e->b); break;
    case EV_PAIRING_REJECTED: printf("pairing rejected (not in pairing mode)"); break;
    case EV_HID_READY:        printf("HID service connected"); break;
    case EV_HID_FAILED:       printf("HID service failed (status 0x%02X)", e->a); break;
    case EV_REARM:            printf("auto connection re-armed"); break;
    case EV_ERASED:           printf("pairing information erased"); break;
    case EV_USB_MOUNTED:      printf("USB mounted"); break;
    case EV_USB_UNMOUNTED:    printf("USB unmounted"); break;
    default:                  printf("event %u (%02X %02X)", e->type, e->a, e->b); break;
    }
    if (e->repeat > 1) {
        printf("  (x%u, last %lu.%03lu)", e->repeat, (unsigned long)(e->last_ms / 1000),
               (unsigned long)(e->last_ms % 1000));
    }
    printf("\n");
}

void event_log_print(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    uint32_t n = total < EVENT_LOG_SIZE ? total : EVENT_LOG_SIZE;
    printf("\n--- Event log (seconds since boot; now %lu.%03lu; %lu of %lu events) ---\n",
           (unsigned long)(now / 1000), (unsigned long)(now % 1000), (unsigned long)n, (unsigned long)total);
    for (uint32_t i = total - n; i < total; i++) print_entry(&entries[i % EVENT_LOG_SIZE]);
    printf("--- end ---\n\n");
}
