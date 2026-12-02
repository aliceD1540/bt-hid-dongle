// USBの記述子（ディスクリプタ）
//
// インターフェイスの構成：
//   0     HIDキーボード（ブートプロトコル対応、6キー）
//   1, 2  シリアル（CDC）：ログ出力（USB_RESET=ON のときは、1200bpsで開くと書き込みモードに切り替わる）
//   3     リセット口（Pico SDKの pico_usb_reset）：picotool から書き込みモードに切り替える。USB_RESET=ON のときだけ出す
//
// USB_RESET（CMakeLists.txt。初期値はオフ）で、USB経由で書き込みモードに切り替える機能を入れるか決める（#5）。
// 判定には、CMakeLists.txt で決める PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE を使う

#include <string.h>

#include "pico/unique_id.h"
#include "pico/usb_reset.h"
#include "tusb.h"
#include "usb_kbd.h"

// ---- USBの識別情報（CLAUDE.md「USBの識別情報」を参照） ----
// VID/PIDは pid.codes のテスト用ID（https://pid.codes/1209/0001/）。専用のPIDを取得したら差し替える。
//
// 【警告】テスト用のPID 0x1209:0x0001 は、誰でも使える共用のIDで、ほかの機器と重複している。
//         手元でのテストにだけ使うこと。再配布・販売・製造する機器には使ってはいけない（pid.codesの規約）。
//         このファームウェアを改変して配布する場合は、自分で専用のPIDを取得すること。
#define USB_VID           0x1209
#define USB_PID           0x0001
#define USB_MANUFACTURER  "project-grimoire.dev"
#define USB_PRODUCT       "US-JIS Keyboard Adapter"
// シリアル番号はチップ固有のID（書き込みモードのPicoと同じ値）にする。
// picotool は書き込みモードに切り替えたあと、同じシリアル番号の機器を探し直すため
static char usb_serial[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];

enum {
    ITF_HID = 0,
    ITF_CDC_CTRL,
    ITF_CDC_DATA,
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
    ITF_RESET,
#endif
    ITF_COUNT,
};
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
_Static_assert(ITF_RESET == PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF,
               "PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF（CMakeLists.txt）をリセット口の番号に合わせる");
_Static_assert(PICO_USB_RESET_SUPPORT_MS_OS_20_DESCRIPTOR,
               "bcdUSB 2.1 にするので、MS OS 2.0記述子も有効にする（CMakeLists.txt）");
#endif

enum {
    STR_LANGID = 0,
    STR_MANUFACTURER,
    STR_PRODUCT,
    STR_SERIAL,
    STR_HID,
    STR_CDC,
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
    STR_RESET,
#endif
};

#define EP_HID_IN    0x81
#define EP_CDC_NOTIF 0x82
#define EP_CDC_OUT   0x03
#define EP_CDC_IN    0x83

// ---- デバイス記述子 ----

static const tusb_desc_device_t desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
    // MS OS 2.0記述子（リセット口をドライバなしで使うため）には bcdUSB 2.1 が必要
    .bcdUSB = 0x0210,
#else
    // リセット口がないときは、MS OS 2.0記述子（BOS記述子）を出さないので、USB 2.0 にする
    // （Windowsは、bcdUSB 2.1 なのにBOS記述子がないと、機器を認識しない）
    .bcdUSB = 0x0200,
#endif
    // CDCはIAD（複数インターフェイスの組）を使うので、Miscクラスにする
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MANUFACTURER,
    .iProduct = STR_PRODUCT,
    .iSerialNumber = STR_SERIAL,
    .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_cb(void) {
    return (const uint8_t *)&desc_device;
}

// ---- HIDのレポート記述子（ブートキーボードと同じ形。キー番号は0〜255まで使える） ----

static const uint8_t desc_hid_report[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(),
};

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance) {
    (void)instance;
    return desc_hid_report;
}

// ---- コンフィギュレーション記述子 ----

#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
#define CONFIG_RESET_DESC_LEN TUD_RPI_RESET_DESC_LEN
#else
#define CONFIG_RESET_DESC_LEN 0
#endif

#define CONFIG_TOTAL_LEN \
    (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + TUD_CDC_DESC_LEN + CONFIG_RESET_DESC_LEN)

static const uint8_t desc_configuration[] = {
    // リモートウェイクアップ（PCがスリープ中にキー入力で起こす）に対応
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_TOTAL_LEN, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 250),
    TUD_HID_DESCRIPTOR(ITF_HID, STR_HID, HID_ITF_PROTOCOL_KEYBOARD, sizeof(desc_hid_report), EP_HID_IN,
                       CFG_TUD_HID_EP_BUFSIZE, 1),
    TUD_CDC_DESCRIPTOR(ITF_CDC_CTRL, STR_CDC, EP_CDC_NOTIF, 8, EP_CDC_OUT, EP_CDC_IN, 64),
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
    TUD_RPI_RESET_DESCRIPTOR(ITF_RESET, STR_RESET),
#endif
};

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return desc_configuration;
}

// ---- 文字列記述子 ----

static const char *const desc_strings[] = {
    [STR_MANUFACTURER] = USB_MANUFACTURER,
    [STR_PRODUCT] = USB_PRODUCT,
    [STR_SERIAL] = usb_serial,
    [STR_HID] = "Keyboard",
    [STR_CDC] = "Log",
#if PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE
    [STR_RESET] = "Reset",
#endif
};

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t buf[32];
    uint8_t len;

    if (index == STR_LANGID) {
        buf[1] = 0x0409;  // 英語（米国）
        len = 1;
    } else {
        if (index >= sizeof(desc_strings) / sizeof(desc_strings[0]) || !desc_strings[index]) return NULL;
        if (index == STR_SERIAL && usb_serial[0] == '\0') {
            pico_get_unique_board_id_string(usb_serial, sizeof(usb_serial));
        }
        const char *s = desc_strings[index];
        len = (uint8_t)strlen(s);
        if (len > 31) len = 31;
        for (uint8_t i = 0; i < len; i++) buf[1 + i] = (uint8_t)s[i];
    }
    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * len + 2));
    return buf;
}
