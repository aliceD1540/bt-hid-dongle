#pragma once

// ピン割り当て（CLAUDE.md の表と合わせる）
#define PIN_PAIR_BUTTON 15  // Picoの20番ピン。内部プルアップ、押すとLOW
#define PIN_LED1        16  // Picoの21番ピン。HIGHで点灯（HHKB #1）
#define PIN_LED2        19  // Picoの25番ピン。HIGHで点灯（HHKB #2）。GND（23番）を挟んでLED 1と対称（#22）

// 使わないピン。LED 1・2の部品をPicoに直接付けるとき、部品がまたぐ（22番・24番）。
// 両隣がLEDのピン（HIGHを出す）とGND（23番）なので、ショートしても安全なよう入力に固定する（#28）
#define PIN_UNUSED_A    17  // Picoの22番ピン（PWMのスライス0のB。LED 1と同じスライス）
#define PIN_UNUSED_B    18  // Picoの24番ピン（PWMのスライス1のA。LED 2と同じスライス）
