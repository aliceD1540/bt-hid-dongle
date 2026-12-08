#pragma once

// キーの押しっぱなしの時間切れ（#35）。
// 電波が途切れると、キーボードからの「離した」レポートが届かず、PCのキーリピートで同じ文字が入り続ける。
// それを防ぐため、キーを KEY_HOLD_TIMEOUT_MS 押し続けたら、PCには離したことにする。
// ドングルからは、電波が途切れたのか、本当に長押ししているのかを見分けられないので、
// オンにすると、時間切れの対象のキーではキーリピートが使えなくなる（作者の使い方に合わせたもの。初期値はオフ）。
//
// - 時間はキーボードごと・キーごとに数える（もう1台には影響しない）
// - 時間切れにしたキーは、キーボードから本当に離したレポートが届くまで、PCに送らない
//   （ほかのキーを押したときのレポートに残っていて、また押された扱いにならないように）
// - 時間切れにしないキー：矢印・Home・End・PageUp・PageDown（カーソルを動かすだけで、文章を書き換えないため）。
//   修飾キーはレポートの別の欄なので、もともと対象外
// - 時間切れの長さは、Windowsのキーリピートが始まるまでの最短（250ms）より短くする。PCの設定に関係なく、リピートが入らないように

#include <stdbool.h>
#include <stdint.h>

#include "hog_host.h"

#define KEY_HOLD_TIMEOUT_MS 200

void key_hold_init(bool enabled);
void key_hold_set_enabled(bool enabled);
bool key_hold_enabled(void);

// キーボード（slot）から届いたレポートで、押されているキーと押した時刻を更新する
void key_hold_update(int slot, const hog_keyboard_report_t *r, uint32_t now_ms);

// レポートから、時間切れにしたキーを除く（PCに送る前の合成に使う）
void key_hold_filter(int slot, const hog_keyboard_report_t *in, hog_keyboard_report_t *out);

// 時間切れを確かめる。新しく時間切れにしたキーがあれば true（PCに送り直す）
bool key_hold_poll(uint32_t now_ms);
