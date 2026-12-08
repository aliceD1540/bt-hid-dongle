// BLEのHIDホスト（HID over GATT）。キーボードを最大2台、同時に接続する
//
// 流れ：
//   ペアリング：HIDサービスを広告している「ペアリングモード」のキーボードを探す
//               → 接続 → ペアリング（パスキーはPCに打ち込んで知らせる）→ HIDサービスに接続
//   再接続　　：ペアリング済みのキーボードをBTstackの自動接続（ホワイトリスト）に登録して待つ
//               （スリープから戻って広告を出すと接続される）→ 再暗号化 → HIDサービスに接続
//
// BTstackの自動接続は、1台つながるたびに止まる。つながるたび・切れるたびに update_auto_connect() で登録し直す。
// 相手を指定した接続（gap_connect）とは同時に使えないので、ペアリングの間は自動接続を止める。

#include "hog_host.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "btstack.h"
#include "btstack_tlv.h"
#include "dongle.h"  // dongle.gatt から生成される（profile_data）
#include "event_log.h"

#define PAIRING_SCAN_TIMEOUT_MS    60000  // ペアリング待ちを続ける時間
#define PAIRING_CONNECT_TIMEOUT_MS 10000  // ペアリングのための接続を待つ時間

// supervision timeout（電波が途切れてから切断と判断するまでの時間）の上限（10ms単位）（#35）。
// 切断と判断するまでは、押していたキーが押されたままになり、PCのキーリピートで入力が続く。
// HHKBは2000msを求めてくるので、受け入れたあと、接続間隔とスレーブレイテンシはそのままで、これに短くし直す
#define SUPERVISION_TIMEOUT_MAX    100    // 1000ms
// 1回の接続で短くし直す回数の上限（キーボードがまた長い値を求めてきて、繰り返しにならないように）
#define SUPERVISION_CAP_MAX_TRIES  3

typedef struct {
    bd_addr_t      addr;
    bd_addr_type_t addr_type;
} stored_device_t;

typedef struct {
    stored_device_t  dev;          // ペアリング済みのキーボード
    bool             bonded;
    bool             need_repair;  // キーボード側に鍵がない（ペアリング情報が消えたなど）。ペアリングし直すまで自動接続しない
    hci_con_handle_t con_handle;
    uint16_t         hids_cid;
    hog_state_t      state;
    hog_keyboard_report_t last_report;
    // 使われている接続の条件（接続したとき・変わったときに更新）（#35）
    uint16_t         conn_interval;   // 1.25ms単位
    uint16_t         conn_latency;
    uint16_t         sup_timeout;     // 10ms単位
    uint8_t          cap_tries;       // この接続で supervision timeout を短くし直した回数
} slot_t;

static slot_t slots[HOG_MAX_KEYBOARDS];
static bool started = false;

// ペアリング
static int pairing_slot = -1;        // ペアリング中の枠（なければ -1）
static stored_device_t pairing_dev;  // ペアリング中のキーボード
static bool scanning = false;
static bool direct_pending = false;  // gap_connect の接続待ち
// いまキーボードに打ってもらうのを待っているパスキー（ボタンでもう一度PCに打ち込むため）
static bool passkey_waiting = false;
static uint32_t passkey_value;
static hci_con_handle_t passkey_handle = HCI_CON_HANDLE_INVALID;

static uint8_t hid_descriptor_storage[1000];  // 2台分のレポートディスクリプタ

static btstack_timer_source_t pairing_timer;
static btstack_packet_callback_registration_t hci_event_reg;
static btstack_packet_callback_registration_t sm_event_reg;
static btstack_packet_callback_registration_t l2cap_event_reg;

static const btstack_tlv_t *tlv_impl;
static void *tlv_context;

static hog_keyboard_cb_t keyboard_cb;
static hog_state_cb_t state_cb;
static hog_passkey_cb_t passkey_cb;

static bool report_log = false;

// 調査用のスキャン（周りでHIDの広告を出している機器を、接続せずに一覧表示する）
#define SURVEY_DURATION_MS 10000
#define SURVEY_MAX_SEEN    12
static bool surveying = false;
static bd_addr_t survey_seen[SURVEY_MAX_SEEN];
static int survey_count = 0;
static btstack_timer_source_t survey_timer;

static void start_scan(void);

// ---- 名前・状態 ----

const char *hog_state_name(hog_state_t s) {
    switch (s) {
    case HOG_STATE_OFF:         return "off";
    case HOG_STATE_IDLE:        return "not paired";
    case HOG_STATE_SCANNING:    return "waiting for pairing";
    case HOG_STATE_WAIT_DEVICE: return "waiting for paired keyboard";
    case HOG_STATE_NEED_REPAIR: return "needs pairing again (double-press the button)";
    case HOG_STATE_CONNECTING:  return "connecting";
    case HOG_STATE_READY:       return "connected";
    }
    return "?";
}

static void set_state(int i, hog_state_t s) {
    if (slots[i].state == s) return;
    slots[i].state = s;
    printf("[BLE] HHKB #%d: %s\n", i + 1, hog_state_name(s));
    event_log_add(EV_STATE, i, (uint8_t)s, 0);
    if (state_cb) state_cb(i, s);
}

// 接続していないときの状態（ペアリング情報があれば「待っている」（鍵がなくなっていれば「ペアリングし直しが必要」）、
// なければ「なし」）
static hog_state_t resting_state(int i) {
    if (!slots[i].bonded) return HOG_STATE_IDLE;
    return slots[i].need_repair ? HOG_STATE_NEED_REPAIR : HOG_STATE_WAIT_DEVICE;
}

hog_state_t hog_host_get_state(int slot) {
    if (slot < 0 || slot >= HOG_MAX_KEYBOARDS) return HOG_STATE_OFF;
    return slots[slot].state;
}

// 1.25ms単位の接続間隔を、ミリ秒（小数2桁）で出す
static void print_interval(uint16_t units) {
    uint32_t x = (uint32_t)units * 125;
    printf("%lu.%02lu ms", (unsigned long)(x / 100), (unsigned long)(x % 100));
}

static void print_conn_params(uint16_t interval, uint16_t latency, uint16_t timeout) {
    printf("interval ");
    print_interval(interval);
    printf(", latency %u, supervision timeout %lu ms", latency, (unsigned long)timeout * 10);
}

void hog_host_print_status(void) {
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        printf("[status] HHKB #%d: %s", i + 1, hog_state_name(slots[i].state));
        if (slots[i].bonded) printf(" (%s)", bd_addr_to_str(slots[i].dev.addr));
        // 暗号鍵の長さ（バイト）。暗号化していなければ出さない（#6）
        if (slots[i].con_handle != HCI_CON_HANDLE_INVALID) {
            uint8_t key_size = gap_encryption_key_size(slots[i].con_handle);
            if (key_size) printf(" key %u bytes", key_size);
            // 接続の条件（#35）。supervision timeout の間は、電波が途切れてもキーが押されたままになる
            printf("\n[status]   ");
            print_conn_params(slots[i].conn_interval, slots[i].conn_latency, slots[i].sup_timeout);
        }
        printf("\n");
    }
    printf("[status] uptime %lu s (g: event log)\n", (unsigned long)(btstack_run_loop_get_time_ms() / 1000));
}

static bool is_connected(int i) {
    return slots[i].con_handle != HCI_CON_HANDLE_INVALID;
}

static int slot_for_handle(hci_con_handle_t h) {
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (slots[i].con_handle == h) return i;
    }
    return -1;
}

static int slot_for_cid(uint16_t cid) {
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (slots[i].hids_cid == cid && cid != 0) return i;
    }
    return -1;
}

static int slot_for_bonded_addr(const bd_addr_t addr) {
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (slots[i].bonded && bd_addr_cmp(slots[i].dev.addr, addr) == 0) return i;
    }
    return -1;
}

// ---- 保存（TLV） ----

static uint32_t tlv_tag(int i) {
    // 'BHD1', 'BHD2'
    return ((uint32_t)'B' << 24) | ((uint32_t)'H' << 16) | ((uint32_t)'D' << 8) | (uint32_t)('1' + i);
}

static void load_bonds(void) {
    btstack_tlv_get_instance(&tlv_impl, &tlv_context);
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        slots[i].bonded = false;
        if (!tlv_impl) continue;
        int len = tlv_impl->get_tag(tlv_context, tlv_tag(i), (uint8_t *)&slots[i].dev, sizeof(stored_device_t));
        slots[i].bonded = (len == (int)sizeof(stored_device_t));
    }
}

static void save_bond(int i) {
    if (tlv_impl) {
        tlv_impl->store_tag(tlv_context, tlv_tag(i), (const uint8_t *)&slots[i].dev, sizeof(stored_device_t));
    }
    slots[i].bonded = true;
}

static void forget_bond(int i) {
    if (slots[i].bonded) {
        gap_delete_bonding(slots[i].dev.addr_type, slots[i].dev.addr);
    }
    if (tlv_impl) tlv_impl->delete_tag(tlv_context, tlv_tag(i));
    slots[i].bonded = false;
}

// ---- 自動接続（ペアリング済みのキーボードを待つ） ----

static void update_auto_connect(void) {
    if (!started || scanning || direct_pending || surveying) return;  // スキャン中は自動接続を使えない
    // つながっている・待たないキーボードを外してから、待つキーボードを登録する
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (!slots[i].bonded) continue;
        bool wait = !is_connected(i) && !slots[i].need_repair;
        if (!wait) gap_auto_connection_stop(slots[i].dev.addr_type, slots[i].dev.addr);
    }
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (!slots[i].bonded) continue;
        bool wait = !is_connected(i) && !slots[i].need_repair;
        if (wait) gap_auto_connection_start(slots[i].dev.addr_type, slots[i].dev.addr);
    }
}

// 保険：ペアリング済みなのにつながっていないキーボードがあれば、定期的に自動接続を止めてから登録し直す。
// 起動直後に2台を同時に待っていたとき、1台がつながったあと、もう1台がつながらないままになったことがあった
// （原因は未解明。再起動では再現しなかった。再暗号化の一時的な失敗で待たなくなっていた（#19）可能性がある）。
// BTstackやチップが接続待ちのまま止まっていても、これで抜け出せる
#define AUTO_CONNECT_REARM_MS 30000
static btstack_timer_source_t rearm_timer;

static void on_rearm_timer(btstack_timer_source_t *ts) {
    bool need = false;
    bool busy = !started || scanning || direct_pending || surveying || pairing_slot >= 0;
    for (int i = 0; i < HOG_MAX_KEYBOARDS && !busy; i++) {
        if (slots[i].state == HOG_STATE_CONNECTING) busy = true;  // 接続処理中なら邪魔しない
        if (slots[i].bonded && !is_connected(i) && !slots[i].need_repair) need = true;
    }
    if (need && !busy) {
#if WANT_HCI_DUMP
        printf("[BLE] A keyboard is not connected; re-arming auto connection\n");
#endif
        event_log_add(EV_REARM, -1, 0, 0);
        gap_auto_connection_stop_all();
        update_auto_connect();
    }
    btstack_run_loop_set_timer(ts, AUTO_CONNECT_REARM_MS);
    btstack_run_loop_add_timer(ts);
}

// ---- キー入力 ----

static void release_all_keys(int i) {
    static const hog_keyboard_report_t empty = {0};
    if (memcmp(&slots[i].last_report, &empty, sizeof(empty)) != 0) {
        slots[i].last_report = empty;
        if (keyboard_cb) keyboard_cb(i, &slots[i].last_report);
    }
}

// HIDレポートを、レポートディスクリプタに従って「修飾キー＋押されているキー」に読み替える
// キーボードのレポートでなければ false
static bool parse_keyboard_report(uint16_t cid, uint8_t service_index, const uint8_t *report, uint16_t len,
                                  hog_keyboard_report_t *out) {
    btstack_hid_parser_t parser;
    btstack_hid_parser_init(&parser,
                            hids_host_descriptor_storage_get_descriptor_data(cid, service_index),
                            hids_host_descriptor_storage_get_descriptor_len(cid, service_index),
                            HID_REPORT_TYPE_INPUT, report, len);
    memset(out, 0, sizeof(*out));
    bool is_keyboard = false;
    int n = 0;
    while (btstack_hid_parser_has_more(&parser)) {
        uint16_t usage_page, usage;
        int32_t value;
        btstack_hid_parser_get_field(&parser, &usage_page, &usage, &value);
        if (usage_page != HID_USAGE_PAGE_KEYBOARD) continue;
        is_keyboard = true;
        if (usage >= 0xE0 && usage <= 0xE7) {
            if (value) out->modifiers |= (uint8_t)(1u << (usage - 0xE0));
        } else if (usage >= 0x04 && value && n < 6) {  // 0x00〜0x03は「なし」やエラー
            out->keys[n++] = (uint8_t)usage;
        }
    }
    return is_keyboard;
}

void hog_host_set_report_log(bool enabled) {
    report_log = enabled;
}

static void handle_hid_report(int i, uint8_t service_index, const uint8_t *report, uint16_t len) {
    if (report_log) {
        printf("[BLE] HHKB #%d report (%u bytes):", i + 1, len);
        for (uint16_t k = 0; k < len; k++) printf(" %02X", report[k]);
        printf("\n");
    }
    hog_keyboard_report_t kb;
    if (!parse_keyboard_report(slots[i].hids_cid, service_index, report, len, &kb)) return;
    if (memcmp(&kb, &slots[i].last_report, sizeof(kb)) == 0) return;
    slots[i].last_report = kb;
    if (keyboard_cb) keyboard_cb(i, &kb);
}

// ---- ペアリング ----

static void end_pairing(void) {
    btstack_run_loop_remove_timer(&pairing_timer);
    if (scanning) {
        gap_stop_scan();
        scanning = false;
    }
    if (direct_pending) {
        gap_connect_cancel();
        direct_pending = false;
    }
    int i = pairing_slot;
    pairing_slot = -1;
    if (i >= 0 && !is_connected(i)) set_state(i, resting_state(i));
    update_auto_connect();
}

static void start_pairing_timer(uint32_t ms, void (*handler)(btstack_timer_source_t *)) {
    btstack_run_loop_remove_timer(&pairing_timer);
    btstack_run_loop_set_timer(&pairing_timer, ms);
    btstack_run_loop_set_timer_handler(&pairing_timer, handler);
    btstack_run_loop_add_timer(&pairing_timer);
}

static void on_pairing_scan_timeout(btstack_timer_source_t *ts) {
    (void)ts;
    printf("[BLE] No keyboard in pairing mode was found; pairing stopped\n");
    end_pairing();
}

static void on_pairing_connect_timeout(btstack_timer_source_t *ts) {
    (void)ts;
    printf("[BLE] Could not connect; scanning again\n");
    gap_connect_cancel();
    direct_pending = false;
    start_scan();
}

static void start_scan(void) {
    printf("[BLE] Scanning for a keyboard for HHKB #%d (HHKB: Fn+Q for pairing mode)\n", pairing_slot + 1);
    gap_auto_connection_stop_all();  // 自動接続とは同時に使えない
    // パッシブスキャン。ほかのキーボードとの通信の時間を残すため、半分の時間だけ受信する
    gap_set_scan_parameters(0, 96, 48);
    gap_start_scan();
    scanning = true;
    set_state(pairing_slot, HOG_STATE_SCANNING);
    start_pairing_timer(PAIRING_SCAN_TIMEOUT_MS, on_pairing_scan_timeout);
}

// ---- 広告の解析 ----

typedef struct {
    bool    has_hid;
    uint8_t flags;
    char    name[32];
} adv_info_t;

static void parse_adv(const uint8_t *packet, adv_info_t *info) {
    const uint8_t *data = gap_event_advertising_report_get_data(packet);
    uint8_t len = gap_event_advertising_report_get_data_length(packet);
    memset(info, 0, sizeof(*info));
    info->has_hid = ad_data_contains_uuid16(len, data, ORG_BLUETOOTH_SERVICE_HUMAN_INTERFACE_DEVICE);

    ad_context_t it;
    for (ad_iterator_init(&it, len, data); ad_iterator_has_more(&it); ad_iterator_next(&it)) {
        uint8_t type = ad_iterator_get_data_type(&it);
        uint8_t dlen = ad_iterator_get_data_len(&it);
        const uint8_t *d = ad_iterator_get_data(&it);
        if (type == BLUETOOTH_DATA_TYPE_FLAGS && dlen >= 1) {
            info->flags = d[0];
        } else if (type == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME ||
                   type == BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME) {
            uint8_t n = dlen < sizeof(info->name) - 1 ? dlen : sizeof(info->name) - 1;
            memcpy(info->name, d, n);
            info->name[n] = '\0';
        }
    }
}

static void survey_report(const uint8_t *packet, const adv_info_t *info) {
    bd_addr_t addr;
    gap_event_advertising_report_get_address(packet, addr);
    for (int i = 0; i < survey_count; i++) {
        if (bd_addr_cmp(survey_seen[i], addr) == 0) return;  // 1台につき1回だけ表示する
    }
    if (survey_count < SURVEY_MAX_SEEN) memcpy(survey_seen[survey_count++], addr, sizeof(bd_addr_t));
    uint8_t type = gap_event_advertising_report_get_address_type(packet);
    int slot = slot_for_bonded_addr(addr);
    char mark[64] = "";
    if (slot >= 0) snprintf(mark, sizeof(mark), " <- paired as HHKB #%d", slot + 1);
    printf("[survey] %s (%s) \"%s\" RSSI %d dBm, %s%s\n", bd_addr_to_str(addr),
           type == BD_ADDR_TYPE_LE_PUBLIC ? "public" : "random", info->name[0] ? info->name : "(no name)",
           (int8_t)gap_event_advertising_report_get_rssi(packet),
           (info->flags & 0x03) ? "pairing mode" : "reconnection advertising", mark);
}

static void handle_adv_report(const uint8_t *packet) {
    adv_info_t info;
    parse_adv(packet, &info);
    if (surveying) {
        if (info.has_hid) survey_report(packet, &info);
        return;
    }
    if (!scanning || pairing_slot < 0) return;
    if (!info.has_hid) return;
    if ((info.flags & 0x03) == 0) return;  // ペアリングモード（Discoverable）でなければ無視

    bd_addr_t addr;
    gap_event_advertising_report_get_address(packet, addr);
    bd_addr_type_t addr_type = (bd_addr_type_t)gap_event_advertising_report_get_address_type(packet);

    // つながっているキーボードは対象外
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        if (is_connected(i) && bd_addr_cmp(slots[i].dev.addr, addr) == 0) return;
    }
    // ペアリングし直しのキーボードなら、元の枠に入れる
    int existing = slot_for_bonded_addr(addr);
    if (existing >= 0 && existing != pairing_slot) {
        int prev = pairing_slot;
        pairing_slot = existing;
        set_state(prev, resting_state(prev));
        set_state(existing, HOG_STATE_SCANNING);
    }

    printf("[BLE] Found keyboard \"%s\" %s (%s). Connecting as HHKB #%d\n",
           info.name[0] ? info.name : "(no name)", bd_addr_to_str(addr),
           addr_type == BD_ADDR_TYPE_LE_PUBLIC ? "public" : "random", pairing_slot + 1);
    gap_stop_scan();
    scanning = false;
    memcpy(pairing_dev.addr, addr, sizeof(bd_addr_t));
    pairing_dev.addr_type = addr_type;
    // ペアリングモードのキーボードとは、必ず新しくペアリングする。
    // 古いペアリング情報が残っていると再暗号化を試みて、キーボード側に鍵がなく失敗するため
    gap_delete_bonding(addr_type, addr);
    direct_pending = true;
    gap_connect(addr, addr_type);
    set_state(pairing_slot, HOG_STATE_CONNECTING);
    start_pairing_timer(PAIRING_CONNECT_TIMEOUT_MS, on_pairing_connect_timeout);
}

// ---- GATT（HIDサービス）のイベント ----

static void handle_hids_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)packet_type;
    (void)channel;
    (void)size;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META) return;

    switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
    case GATTSERVICE_SUBEVENT_HID_SERVICE_CONNECTED: {
        int i = slot_for_cid(gattservice_subevent_hid_service_connected_get_hids_cid(packet));
        if (i < 0) break;
        uint8_t status = gattservice_subevent_hid_service_connected_get_status(packet);
        if (status != ERROR_CODE_SUCCESS) {
            printf("[BLE] HHKB #%d: HID service connection failed (status 0x%02X)\n", i + 1, status);
            event_log_add(EV_HID_FAILED, i, status, 0);
            gap_disconnect(slots[i].con_handle);
            break;
        }
        printf("[BLE] HHKB #%d: HID service connected. Ready for key input\n", i + 1);
        event_log_add(EV_HID_READY, i, 0, 0);
        set_state(i, HOG_STATE_READY);
        break;
    }
    case GATTSERVICE_SUBEVENT_HID_SERVICE_DISCONNECTED: {
        int i = slot_for_cid(gattservice_subevent_hid_service_disconnected_get_hids_cid(packet));
        if (i >= 0) printf("[BLE] HHKB #%d: HID service disconnected\n", i + 1);
        break;
    }
    case GATTSERVICE_SUBEVENT_HID_REPORT: {
        int i = slot_for_cid(gattservice_subevent_hid_report_get_hids_cid(packet));
        if (i < 0) break;
        handle_hid_report(i, gattservice_subevent_hid_report_get_service_index(packet),
                          gattservice_subevent_hid_report_get_report(packet),
                          gattservice_subevent_hid_report_get_report_len(packet));
        break;
    }
    default:
        break;
    }
}

static void connect_hid_service(int i) {
    printf("[BLE] HHKB #%d: Looking for HID service\n", i + 1);
    uint8_t status = hids_host_connect(slots[i].con_handle, handle_hids_event, HID_PROTOCOL_MODE_REPORT,
                                       &slots[i].hids_cid);
    if (status != ERROR_CODE_SUCCESS) {
        printf("[BLE] HHKB #%d: Could not start HID service connection (status 0x%02X)\n", i + 1, status);
        event_log_add(EV_HID_FAILED, i, status, 0);
        gap_disconnect(slots[i].con_handle);
    }
}

// ---- HCI・GAPのイベント ----

// supervision timeout が上限より長ければ、接続間隔とスレーブレイテンシはそのままで、上限まで短くし直す（#35）。
// 接続の条件の変更はセントラル（ドングル）から始める手続きなので、キーボードは断れない
static void cap_supervision_timeout(int i) {
    uint16_t interval = slots[i].conn_interval;
    uint16_t latency = slots[i].conn_latency;
    uint16_t timeout = slots[i].sup_timeout;
    if (timeout <= SUPERVISION_TIMEOUT_MAX) return;
    // 規格の条件：supervision timeout > (1 + スレーブレイテンシ) × 接続間隔 × 2
    // 10ms単位では (1 + latency) × interval × 1.25 × 2 / 10 = (1 + latency) × interval / 4
    uint32_t min_timeout = ((uint32_t)(1 + latency) * interval) / 4 + 1;
    if (min_timeout > SUPERVISION_TIMEOUT_MAX) {
        printf("[BLE] HHKB #%d: Supervision timeout kept (%lu ms needed for these params)\n", i + 1,
               (unsigned long)min_timeout * 10);
        event_log_add4(EV_CONN_CAP_SKIPPED, i, (uint16_t)min_timeout, 0, 0, 0);
        return;
    }
    if (slots[i].cap_tries >= SUPERVISION_CAP_MAX_TRIES) {
        printf("[BLE] HHKB #%d: Supervision timeout kept (already shortened %u times)\n", i + 1,
               slots[i].cap_tries);
        event_log_add4(EV_CONN_CAP_GAVE_UP, i, slots[i].cap_tries, 0, 0, 0);
        return;
    }
    slots[i].cap_tries++;
    printf("[BLE] HHKB #%d: Shortening supervision timeout to %u ms\n", i + 1, SUPERVISION_TIMEOUT_MAX * 10);
    event_log_add4(EV_CONN_CAP, i, SUPERVISION_TIMEOUT_MAX, 0, 0, 0);
    gap_update_connection_parameters(slots[i].con_handle, interval, interval, latency, SUPERVISION_TIMEOUT_MAX);
}

// 接続の条件を覚えて、出来事の記録に残す（#35）
static void note_conn_params(int i, uint16_t interval, uint16_t latency, uint16_t timeout) {
    slots[i].conn_interval = interval;
    slots[i].conn_latency = latency;
    slots[i].sup_timeout = timeout;
    printf("[BLE] HHKB #%d: Connection params: ", i + 1);
    print_conn_params(interval, latency, timeout);
    printf("\n");
    event_log_add4(EV_CONN_PARAMS, i, interval, latency, timeout, 0);
}

// キーボードが求めた接続の条件を記録する（#35）。受け入れるかどうかはBTstackが決める
static void note_param_request(event_type_t type, hci_con_handle_t handle, uint16_t min, uint16_t max,
                               uint16_t latency, uint16_t timeout) {
    int i = slot_for_handle(handle);
    if (i < 0) return;
    printf("[BLE] HHKB #%d: Keyboard requested params (%s): interval ", i + 1,
           type == EV_CONN_PARAM_REQ ? "L2CAP" : "LL");
    print_interval(min);
    printf(" - ");
    print_interval(max);
    printf(", latency %u, supervision timeout %lu ms\n", latency, (unsigned long)timeout * 10);
    event_log_add4(type, i, min, max, latency, timeout);
}

static void handle_connection_update_complete(const uint8_t *packet) {
    hci_con_handle_t handle = hci_subevent_le_connection_update_complete_get_connection_handle(packet);
    int i = slot_for_handle(handle);
    if (i < 0) return;
    uint8_t status = hci_subevent_le_connection_update_complete_get_status(packet);
    if (status != ERROR_CODE_SUCCESS) {
        printf("[BLE] HHKB #%d: Connection update failed (status 0x%02X)\n", i + 1, status);
        event_log_add(EV_CONN_UPDATE_FAILED, i, status, 0);
        return;
    }
    note_conn_params(i, hci_subevent_le_connection_update_complete_get_conn_interval(packet),
                     hci_subevent_le_connection_update_complete_get_conn_latency(packet),
                     hci_subevent_le_connection_update_complete_get_supervision_timeout(packet));
    cap_supervision_timeout(i);
}

// L2CAPのイベント（キーボードからの接続の条件の変更の求め）
static void handle_l2cap_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    if (hci_event_packet_get_type(packet) != L2CAP_EVENT_CONNECTION_PARAMETER_UPDATE_REQUEST) return;
    note_param_request(EV_CONN_PARAM_REQ, l2cap_event_connection_parameter_update_request_get_handle(packet),
                       l2cap_event_connection_parameter_update_request_get_interval_min(packet),
                       l2cap_event_connection_parameter_update_request_get_interval_max(packet),
                       l2cap_event_connection_parameter_update_request_get_latency(packet),
                       l2cap_event_connection_parameter_update_request_get_timeout_multiplier(packet));
}

static void handle_connection_complete(const uint8_t *packet) {
    uint8_t status = gap_subevent_le_connection_complete_get_status(packet);
    bd_addr_t addr;
    gap_subevent_le_connection_complete_get_peer_address(packet, addr);
    bool was_direct = direct_pending;
    if (status != ERROR_CODE_SUCCESS) {
        // 接続要求を取り消したときなど
        if (was_direct) direct_pending = false;
        event_log_add(EV_CONNECT_FAILED, was_direct ? pairing_slot : -1, status, 0);
        return;
    }
    hci_con_handle_t handle = gap_subevent_le_connection_complete_get_connection_handle(packet);

    int i = -1;
    if (was_direct && pairing_slot >= 0 && bd_addr_cmp(addr, pairing_dev.addr) == 0) {
        i = pairing_slot;  // ペアリングのための接続
        direct_pending = false;
        btstack_run_loop_remove_timer(&pairing_timer);
    } else {
        i = slot_for_bonded_addr(addr);  // 自動接続で、ペアリング済みのキーボードがつながった
        if (i >= 0 && is_connected(i)) i = -1;
    }
    if (i < 0) {
        printf("[BLE] Unknown device %s connected; disconnecting\n", bd_addr_to_str(addr));
        event_log_add(EV_UNKNOWN_DEVICE, -1, addr[4], addr[5]);
        gap_disconnect(handle);
        update_auto_connect();
        return;
    }

    slots[i].con_handle = handle;
    slots[i].hids_cid = 0;
    slots[i].cap_tries = 0;
    printf("[BLE] HHKB #%d: Connected (%s). Encrypting\n", i + 1, bd_addr_to_str(addr));
    event_log_add(EV_CONNECTED, i, addr[4], addr[5]);
    // 接続したときの条件はドングルの初期値（supervision timeout 720ms）なので、ここでは短くし直さない
    note_conn_params(i, gap_subevent_le_connection_complete_get_conn_interval(packet),
                     gap_subevent_le_connection_complete_get_conn_latency(packet),
                     gap_subevent_le_connection_complete_get_supervision_timeout(packet));
    set_state(i, HOG_STATE_CONNECTING);
    sm_request_pairing(handle);  // ペアリング済みなら再暗号化、まだなら新しくペアリング
    update_auto_connect();       // ほかのキーボードの自動接続を登録し直す
}

static void handle_disconnection(const uint8_t *packet) {
    hci_con_handle_t handle = hci_event_disconnection_complete_get_connection_handle(packet);
    int i = slot_for_handle(handle);
    if (i < 0) return;
    uint8_t reason = hci_event_disconnection_complete_get_reason(packet);
    printf("[BLE] HHKB #%d: Disconnected (reason 0x%02X)\n", i + 1, reason);
    event_log_add(EV_DISCONNECTED, i, reason, 0);
    if (passkey_waiting && passkey_handle == handle) passkey_waiting = false;
    slots[i].con_handle = HCI_CON_HANDLE_INVALID;
    slots[i].hids_cid = 0;
    release_all_keys(i);
    if (pairing_slot == i) {
        // ペアリングの途中で切れた。同じ失敗を繰り返さないように、自動ではやり直さない
        pairing_slot = -1;
        btstack_run_loop_remove_timer(&pairing_timer);
    }
    set_state(i, resting_state(i));
    update_auto_connect();
}

static void handle_hci_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;

    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE: {
        if (btstack_event_state_get_state(packet) != HCI_STATE_WORKING) break;
        bd_addr_t local;
        gap_local_bd_addr(local);
        printf("[BLE] Bluetooth started (dongle address %s)\n", bd_addr_to_str(local));
        event_log_add(EV_BT_STARTED, -1, 0, 0);
        started = true;
        load_bonds();
        btstack_run_loop_set_timer(&rearm_timer, AUTO_CONNECT_REARM_MS);
        btstack_run_loop_set_timer_handler(&rearm_timer, on_rearm_timer);
        btstack_run_loop_add_timer(&rearm_timer);
        bool any = false;
        for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
            set_state(i, resting_state(i));
            if (slots[i].bonded) {
                printf("[BLE] HHKB #%d: Waiting for paired keyboard %s\n", i + 1,
                       bd_addr_to_str(slots[i].dev.addr));
                any = true;
            }
        }
        if (any) {
            update_auto_connect();
        } else {
            printf("[BLE] No pairing information\n");
            hog_host_start_pairing();
        }
        break;
    }
    case GAP_EVENT_ADVERTISING_REPORT:
        handle_adv_report(packet);
        break;
    case HCI_EVENT_META_GAP:
        if (hci_event_gap_meta_get_subevent_code(packet) == GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
            handle_connection_complete(packet);
        }
        break;
    case HCI_EVENT_LE_META:
        switch (hci_event_le_meta_get_subevent_code(packet)) {
        case HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE:
            handle_connection_update_complete(packet);
            break;
        case HCI_SUBEVENT_LE_REMOTE_CONNECTION_PARAMETER_REQUEST:
            note_param_request(EV_CONN_PARAM_REQ_LL,
                               hci_subevent_le_remote_connection_parameter_request_get_connection_handle(packet),
                               hci_subevent_le_remote_connection_parameter_request_get_interval_min(packet),
                               hci_subevent_le_remote_connection_parameter_request_get_interval_max(packet),
                               hci_subevent_le_remote_connection_parameter_request_get_latency(packet),
                               hci_subevent_le_remote_connection_parameter_request_get_timeout(packet));
            break;
        default:
            break;
        }
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        handle_disconnection(packet);
        break;
    default:
        break;
    }
}

// ---- セキュリティマネージャ（ペアリング）のイベント ----

// Bluetooth Core Spec Vol 3, Part H, 3.5.5 の Pairing Failed の理由
static const char *pairing_failed_reason_name(uint8_t reason) {
    switch (reason) {
    case 0x01: return "Passkey Entry Failed";
    case 0x02: return "OOB Not Available";
    case 0x03: return "Authentication Requirements (IO capability / MITM mismatch)";
    case 0x04: return "Confirm Value Failed";
    case 0x05: return "Pairing Not Supported";
    case 0x06: return "Encryption Key Size";
    case 0x07: return "Command Not Supported";
    case 0x08: return "Unspecified Reason";
    case 0x09: return "Repeated Attempts";
    case 0x0A: return "Invalid Parameters";
    case 0x0B: return "DHKey Check Failed";
    case 0x0C: return "Numeric Comparison Failed";
    default:   return "other";
    }
}

// 再暗号化の失敗が、キーボード側に鍵がない（ペアリング情報が消えた・ほかの機器とペアリングし直して上書きされた）
// ことによるものか。BTstackは次の値で知らせてくる
//   ERROR_CODE_PIN_OR_KEY_MISSING：暗号化の開始をキーボードに断られた、
//                                  またはキーボードが再暗号化ではなく新しいペアリングを求めてきた
//   ERROR_CODE_AUTHENTICATION_FAILURE：キーボードから Pairing Failed が届いた
// これ以外（接続の時間切れ、途中での切断、MIC Failure など）は一時的な失敗として扱い、自動接続を続ける
static bool is_key_missing(uint8_t status) {
    return status == ERROR_CODE_PIN_OR_KEY_MISSING || status == ERROR_CODE_AUTHENTICATION_FAILURE;
}

// ペアリング待ち（ボタンの2回押しなど）で、いま接続しているキーボードとの接続か
static bool is_pairing_connection(hci_con_handle_t handle) {
    return pairing_slot >= 0 && slot_for_handle(handle) == pairing_slot;
}

static void handle_sm_event(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;

    switch (hci_event_packet_get_type(packet)) {
    // パスキーを使わない方式は受け付けない（apply_security() でパスキー方式だけを許しているので、通常は来ない）
    case SM_EVENT_JUST_WORKS_REQUEST:
        printf("[BLE] Declined pairing without passkey (Just Works)\n");
        sm_bonding_decline(sm_event_just_works_request_get_handle(packet));
        break;
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST:
        printf("[BLE] Declined pairing without passkey (Numeric Comparison)\n");
        sm_bonding_decline(sm_event_numeric_comparison_request_get_handle(packet));
        break;
    case SM_EVENT_PASSKEY_DISPLAY_NUMBER: {
        hci_con_handle_t handle = sm_event_passkey_display_number_get_handle(packet);
        // ペアリング待ちでないとき（ペアリング済みのキーボードの再接続など）のペアリングは受け付けない
        if (!is_pairing_connection(handle)) {
            printf("[BLE] Declined pairing: not in pairing mode (double-press the button to pair)\n");
            sm_bonding_decline(handle);
            gap_disconnect(handle);
            break;
        }
        // パスキーは毎回BTstackがランダムに作る。シリアルに表示し、USBキーボードとしてPCにも打ち込む
        uint32_t passkey = sm_event_passkey_display_number_get_passkey(packet);
        passkey_waiting = true;
        passkey_value = passkey;
        passkey_handle = handle;
        printf("\n****************************************************\n");
        printf("  Type  %06" PRIu32 "  on the keyboard and press Enter\n", passkey);
        printf("****************************************************\n\n");
        if (passkey_cb) passkey_cb(passkey);
        break;
    }
    case SM_EVENT_IDENTITY_CREATED: {
        // ランダムアドレスを使うキーボードは、ペアリングで本当のアドレス（Identity Address）がわかる
        int i = slot_for_handle(sm_event_identity_created_get_handle(packet));
        if (i < 0 || i != pairing_slot) break;
        sm_event_identity_created_get_identity_address(packet, pairing_dev.addr);
        pairing_dev.addr_type = (bd_addr_type_t)sm_event_identity_created_get_identity_addr_type(packet);
        printf("[BLE] HHKB #%d: Identity Address %s\n", i + 1, bd_addr_to_str(pairing_dev.addr));
        break;
    }
    case SM_EVENT_PAIRING_COMPLETE: {
        if (sm_event_pairing_complete_get_handle(packet) == passkey_handle) passkey_waiting = false;
        int i = slot_for_handle(sm_event_pairing_complete_get_handle(packet));
        if (i < 0) break;
        uint8_t status = sm_event_pairing_complete_get_status(packet);
        if (status == ERROR_CODE_SUCCESS && i != pairing_slot) {
            // ペアリング待ちでないのにペアリングが完了した（通常は起きない。上のパスキーの段階で断っている）。
            // この接続で保存された鍵は使わない。同じアドレスの鍵を消して切断し、ペアリングし直すまで自動接続しない
            printf("[BLE] HHKB #%d: Rejected pairing made outside pairing mode. "
                   "Double-press the button to pair again\n", i + 1);
            event_log_add(EV_PAIRING_REJECTED, i, 0, 0);
            gap_delete_bonding(slots[i].dev.addr_type, slots[i].dev.addr);
            slots[i].need_repair = true;
            gap_disconnect(slots[i].con_handle);
            break;
        }
        if (status == ERROR_CODE_SUCCESS) {
            // 暗号鍵の長さ（バイト）。ペアリングのときに、双方が提案した最大値の小さい方に決まる（#6）
            uint8_t key_size = gap_encryption_key_size(slots[i].con_handle);
            printf("[BLE] HHKB #%d: Paired (key size %u bytes)\n", i + 1, key_size);
            event_log_add(EV_PAIRING_OK, i, key_size, 0);
            // 前にこの枠に入っていた別のキーボードのペアリング情報を消してから、新しいものを保存する
            if (slots[i].bonded && bd_addr_cmp(slots[i].dev.addr, pairing_dev.addr) != 0) {
                printf("[BLE] HHKB #%d: Replacing previous keyboard %s\n", i + 1,
                       bd_addr_to_str(slots[i].dev.addr));
                gap_delete_bonding(slots[i].dev.addr_type, slots[i].dev.addr);
            }
            slots[i].dev = pairing_dev;
            pairing_slot = -1;
            slots[i].need_repair = false;
            save_bond(i);
            connect_hid_service(i);
            update_auto_connect();
        } else {
            uint8_t reason = sm_event_pairing_complete_get_reason(packet);
            event_log_add(EV_PAIRING_FAILED, i, status, reason);
            printf("[BLE] HHKB #%d: Pairing failed (status 0x%02X, reason 0x%02X: %s)\n", i + 1, status,
                   reason, pairing_failed_reason_name(reason));
#if WANT_HCI_DUMP
            printf("[BLE] To try other settings, change them with i / m / c, then p (or double-press the button)\n");
#endif
            hog_host_print_security();
            gap_disconnect(slots[i].con_handle);
        }
        break;
    }
    case SM_EVENT_REENCRYPTION_COMPLETE: {
        int i = slot_for_handle(sm_event_reencryption_complete_get_handle(packet));
        if (i < 0) break;
        uint8_t status = sm_event_reencryption_complete_get_status(packet);
        if (status == ERROR_CODE_SUCCESS) {
            // 再暗号化では、ペアリングのときに決まった長さの鍵を使う（#6）
            uint8_t key_size = gap_encryption_key_size(slots[i].con_handle);
            printf("[BLE] HHKB #%d: Re-encrypted (key size %u bytes)\n", i + 1, key_size);
            event_log_add(EV_REENC_OK, i, key_size, 0);
            connect_hid_service(i);
        } else if (is_key_missing(status)) {
            // キーボード側でペアリング情報が消えている。ペアリングし直すまで自動接続しない
            // （つないでも毎回失敗するだけなので）
            printf("[BLE] HHKB #%d: Re-encryption failed (status 0x%02X): the keyboard has no key. "
                   "Double-press the button to pair again\n", i + 1, status);
            event_log_add(EV_REENC_NEED_PAIR, i, status, 0);
            slots[i].need_repair = true;
            gap_disconnect(slots[i].con_handle);
        } else {
            // 暗号化の途中で接続が切れた・時間切れなど、一時的な失敗。自動接続を続ける（切断のイベントで登録し直す）。
            // HHKBの接続先を切り替えたときに起きることがある。以前はここでも待つのをやめていたため、
            // ドングルを挿し直すまで再接続しなかった（#19）
            printf("[BLE] HHKB #%d: Re-encryption failed (status 0x%02X). Will reconnect\n", i + 1, status);
            event_log_add(EV_REENC_RETRY, i, status, 0);
            if (is_connected(i)) gap_disconnect(slots[i].con_handle);
        }
        break;
    }
    default:
        break;
    }
}

// ---- ペアリングの条件（調査用に実行中に切り替えられる） ----

// ドングルが名乗る入出力の能力。DISPLAY_ONLYなら、キーボードがパスキー入力を求めたときにシリアルに表示する
static const io_capability_t io_caps[] = {
    IO_CAPABILITY_DISPLAY_ONLY,
    IO_CAPABILITY_KEYBOARD_DISPLAY,
    IO_CAPABILITY_NO_INPUT_NO_OUTPUT,
    IO_CAPABILITY_KEYBOARD_ONLY,
};
static const char *const io_cap_names[] = {
    "DisplayOnly", "KeyboardDisplay", "NoInputNoOutput", "KeyboardOnly",
};
static int io_cap_index = 0;
static bool want_mitm = false;
static bool want_sc = true;

static void apply_security(void) {
    // BTstackは ENABLE_LE_SECURE_CONNECTIONS があると、初期設定で「Secure Connectionsだけを許す」モードになる。
    // HHKB（BT 4.2）は従来方式（LE Legacy Pairing）なので、このモードを切る
    sm_set_secure_connections_only_mode(false);
    // 暗号鍵は16バイトだけを受け入れる（BTstackの初期値と同じ）。HHKBは16バイトを使う（2台とも確認済み。#6）。
    // 16バイト未満の鍵しか使えないキーボードは、ペアリングが reason 0x06（Encryption Key Size）で失敗する。
    // そうしたキーボードを使うときは、最小を下げる（例：(7, 16)。短い鍵ほど解読されやすくなる）
    sm_set_encryption_key_size_range(16, 16);
    sm_set_io_capabilities(io_caps[io_cap_index]);
    // ペアリングはパスキー方式だけを受け付ける（Just Works・数値比較・OOBは断る）。
    // HHKBはパスキー方式でペアリングする。入出力の能力を調査用に切り替えても、この制限は外さない
    sm_set_accepted_stk_generation_methods(SM_STK_GENERATION_METHOD_PASSKEY);
    // パスキーは固定にしない（sm_use_fixed_passkey_in_display_role を呼ばない）。BTstackが毎回ランダムに作り、
    // SM_EVENT_PASSKEY_DISPLAY_NUMBER で知らせてくるので、PCに打ち込んで見せる
    uint8_t auth = SM_AUTHREQ_BONDING;
    if (want_sc) auth |= SM_AUTHREQ_SECURE_CONNECTION;
    if (want_mitm) auth |= SM_AUTHREQ_MITM_PROTECTION;
    sm_set_authentication_requirements(auth);
}

void hog_host_print_security(void) {
    printf("[BLE] Pairing settings: IO=%s, MITM=%s, Secure Connections=%s, method=passkey only, passkey=random (typed to the PC)\n",
           io_cap_names[io_cap_index], want_mitm ? "required" : "not required",
           want_sc ? "on" : "off");
}

void hog_host_cycle_io_capability(void) {
    io_cap_index = (io_cap_index + 1) % (int)(sizeof(io_caps) / sizeof(io_caps[0]));
    apply_security();
    hog_host_print_security();
}

void hog_host_toggle_mitm(void) {
    want_mitm = !want_mitm;
    apply_security();
    hog_host_print_security();
}

void hog_host_toggle_sc(void) {
    want_sc = !want_sc;
    apply_security();
    hog_host_print_security();
}

// ---- 公開する関数 ----

void hog_host_init(hog_keyboard_cb_t kb_cb, hog_state_cb_t st_cb, hog_passkey_cb_t pk_cb) {
    keyboard_cb = kb_cb;
    state_cb = st_cb;
    passkey_cb = pk_cb;
    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        memset(&slots[i], 0, sizeof(slots[i]));
        slots[i].con_handle = HCI_CON_HANDLE_INVALID;
        slots[i].state = HOG_STATE_OFF;
    }

    l2cap_init();

    sm_init();
    apply_security();

    gatt_client_init();
    att_server_init(profile_data, NULL, NULL);
    hids_host_init(hid_descriptor_storage, sizeof(hid_descriptor_storage));

    hci_event_reg.callback = &handle_hci_event;
    hci_add_event_handler(&hci_event_reg);
    sm_event_reg.callback = &handle_sm_event;
    sm_add_event_handler(&sm_event_reg);
    l2cap_event_reg.callback = &handle_l2cap_event;
    l2cap_add_event_handler(&l2cap_event_reg);
}

void hog_host_start(void) {
    hci_power_control(HCI_POWER_ON);
}

void hog_host_start_pairing(void) {
    if (!started) return;
    if (pairing_slot >= 0) {
        // キーボードとつながってパスキーを待っているなら、同じパスキーをもう一度PCに打ち込む
        // （この間はボタンを押しても何もしていなかったので、ほかの操作を邪魔しない）
        if (passkey_waiting && is_connected(pairing_slot) && slots[pairing_slot].con_handle == passkey_handle) {
            printf("[BLE] Typing the passkey again\n");
            if (passkey_cb) passkey_cb(passkey_value);
            return;
        }
        // ペアリング中なら探し直す
        if (direct_pending) {
            gap_connect_cancel();
            direct_pending = false;
        }
        if (!is_connected(pairing_slot)) {
            start_scan();
        }
        return;
    }
    // 入れる枠：空いている枠 → ペアリングし直しが必要な枠 → つながっていない枠
    int target = -1;
    for (int i = 0; i < HOG_MAX_KEYBOARDS && target < 0; i++) {
        if (!slots[i].bonded) target = i;
    }
    for (int i = 0; i < HOG_MAX_KEYBOARDS && target < 0; i++) {
        if (slots[i].need_repair && !is_connected(i)) target = i;
    }
    for (int i = 0; i < HOG_MAX_KEYBOARDS && target < 0; i++) {
        if (!is_connected(i)) target = i;
    }
    if (target < 0) {
        printf("[BLE] Both keyboards are connected; cannot pair (to replace one, turn it off first)\n");
        return;
    }
    pairing_slot = target;
    event_log_add(EV_PAIRING_START, target, 0, 0);
    start_scan();
}

static void on_survey_done(btstack_timer_source_t *ts) {
    (void)ts;
    gap_stop_scan();
    surveying = false;
    printf("[survey] Done (%d HID devices found). Back to auto connection\n", survey_count);
    hog_host_print_status();
    update_auto_connect();
}

void hog_host_survey(void) {
    if (!started) return;
    if (surveying || scanning || direct_pending || pairing_slot >= 0) {
        printf("[survey] Not available while pairing or surveying\n");
        return;
    }
    printf("[survey] Listing HID advertisers for %d seconds (no connection)\n", SURVEY_DURATION_MS / 1000);
    hog_host_print_status();
    surveying = true;
    survey_count = 0;
    gap_auto_connection_stop_all();  // スキャンとは同時に使えないので、いったん止める
    // アクティブスキャンにして、名前（スキャン応答に入っていることがある）も受け取る
    gap_set_scan_parameters(1, 96, 48);
    gap_start_scan();
    btstack_run_loop_set_timer(&survey_timer, SURVEY_DURATION_MS);
    btstack_run_loop_set_timer_handler(&survey_timer, on_survey_done);
    btstack_run_loop_add_timer(&survey_timer);
}

void hog_host_erase_bondings(void) {
    if (!started) return;
    // ペアリング中ならやめる
    btstack_run_loop_remove_timer(&pairing_timer);
    if (scanning) {
        gap_stop_scan();
        scanning = false;
    }
    if (direct_pending) {
        gap_connect_cancel();
        direct_pending = false;
    }
    pairing_slot = -1;
    gap_auto_connection_stop_all();

    for (int i = 0; i < HOG_MAX_KEYBOARDS; i++) {
        forget_bond(i);
        slots[i].need_repair = false;
        if (is_connected(i)) {
            gap_disconnect(slots[i].con_handle);  // 切断のイベントで状態を「ペアリング情報なし」にする
        } else {
            set_state(i, HOG_STATE_IDLE);
        }
    }
    // ほかに残っているペアリング情報（以前のテストのものなど）も消す
    int count = 0;
    for (int i = 0; i < le_device_db_max_count(); i++) {
        int addr_type;
        bd_addr_t addr;
        le_device_db_info(i, &addr_type, addr, NULL);
        if (addr_type == BD_ADDR_TYPE_UNKNOWN) continue;
        gap_delete_bonding((bd_addr_type_t)addr_type, addr);
        count++;
    }
    printf("[BLE] Erased all pairing information (%d entries in the device DB)\n", count);
    event_log_add(EV_ERASED, -1, 0, 0);
}
