#pragma once

#include <stdint.h>

// 出来事の記録（調査用）。接続・切断・暗号化の結果などを、時刻付きでRAMに貯めておき、シリアルの g で表示する。
// シリアルを開いていなかったときに起きた不具合でも、抜く前にシリアルを開けば、そこまでの流れがわかるように。
// RAMにしかないので、電源が切れると消える。
//
// 記録が EVENT_LOG_SIZE 件を超えたら、古いものから上書きする。
// 直前と同じ出来事（種類・枠・値がすべて同じ）が続いたときは、件数を増やさず回数を数える
// （30秒ごとの自動接続の登録し直しなどで、記録が埋まらないように）

#define EVENT_LOG_SIZE 128

typedef enum {
    EV_BT_STARTED,      // Bluetoothを起動した
    EV_STATE,           // 枠の状態が変わった（a = hog_state_t）
    EV_CONNECTED,       // 接続した（a, b = 相手のアドレスの下2バイト）
    EV_CONNECT_FAILED,  // 接続に失敗した（a = status）
    EV_UNKNOWN_DEVICE,  // 知らない機器がつながったので切断した（a, b = アドレスの下2バイト）
    EV_DISCONNECTED,    // 切断された（a = 理由）
    EV_REENC_OK,        // 再暗号化できた（a = 暗号鍵の長さ（バイト））
    EV_REENC_RETRY,     // 再暗号化に失敗した。一時的な失敗なので、自動接続を続ける（a = status）
    EV_REENC_NEED_PAIR, // 再暗号化に失敗した。キーボード側に鍵がないので、ペアリングし直すまで待たない（a = status）
    EV_PAIRING_START,   // ペアリング待ちを始めた
    EV_PAIRING_OK,      // ペアリングできた（a = 暗号鍵の長さ（バイト））
    EV_PAIRING_FAILED,  // ペアリングに失敗した（a = status, b = reason）
    EV_PAIRING_REJECTED,// ペアリング待ちでないペアリングを断った
    EV_HID_READY,       // HIDサービスに接続した
    EV_HID_FAILED,      // HIDサービスに接続できなかった（a = status）
    EV_REARM,           // つながっていないキーボードがあるので、自動接続を登録し直した（30秒ごと）
    EV_ERASED,          // ペアリング情報を消した
    EV_USB_MOUNTED,     // PCに認識された
    EV_USB_UNMOUNTED,   // PCから切り離された
    // 接続の条件（#35）。a = 接続間隔（1.25ms単位）、b = スレーブレイテンシ、c = supervision timeout（10ms単位）
    EV_CONN_PARAMS,     // 使われている接続の条件（接続したとき・変わったとき）
    EV_CONN_UPDATE_FAILED, // 接続の条件の変更に失敗した（a = status）
    // キーボードが求めた接続の条件。a = 接続間隔の最小、b = 最大（1.25ms単位）、c = スレーブレイテンシ、d = supervision timeout（10ms単位）
    EV_CONN_PARAM_REQ,     // L2CAPのConnection Parameter Update Request
    EV_CONN_PARAM_REQ_LL,  // リンク層のRemote Connection Parameter Request
    // supervision timeout の上限（#35）
    EV_CONN_CAP,           // supervision timeout を短くし直した（a = 新しい値（10ms単位））
    EV_CONN_CAP_SKIPPED,   // 接続間隔とスレーブレイテンシの都合で、上限まで短くできない（a = 必要な値（10ms単位））
    EV_CONN_CAP_GAVE_UP,   // 短くし直す回数の上限に達したので、そのままにした（a = 回数）
} event_type_t;

// slot は枠の番号（0 = HHKB #1）。枠に関係なければ -1
void event_log_add(event_type_t type, int slot, uint8_t a, uint8_t b);
// 16ビットの値を4つまで持つ出来事用（接続の条件など）
void event_log_add4(event_type_t type, int slot, uint16_t a, uint16_t b, uint16_t c, uint16_t d);
void event_log_print(void);
