#pragma once

// ピン割り当て（CLAUDE.md の表と合わせる）
#define PIN_PAIR_BUTTON 15  // Picoの20番ピン。内部プルアップ、押すとLOW
#define PIN_LED1        16  // Picoの21番ピン。HIGHで点灯（HHKB #1）
#define PIN_LED2        19  // Picoの25番ピン。HIGHで点灯（HHKB #2）。GND（23番）を挟んでLED 1と対称（#22）
