// TinyUSBの設定（USBデバイス：キーボード（HID）＋シリアル（CDC）＋書き込み用のリセット口）
#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H

#define CFG_TUSB_RHPORT0_MODE   (OPT_MODE_DEVICE)
#define CFG_TUD_ENDPOINT0_SIZE  64

#define CFG_TUD_HID             1
#define CFG_TUD_CDC             1
#define CFG_TUD_MSC             0
#define CFG_TUD_MIDI            0
#define CFG_TUD_VENDOR          0   // リセット口はPico SDK（pico_usb_reset）の独自ドライバで扱う

#define CFG_TUD_HID_EP_BUFSIZE  8

// ログをまとめて出すことがあるので、送信側は大きめにする
#define CFG_TUD_CDC_RX_BUFSIZE  256
#define CFG_TUD_CDC_TX_BUFSIZE  2048
#define CFG_TUD_CDC_EP_BUFSIZE  64

#endif // TUSB_CONFIG_H
