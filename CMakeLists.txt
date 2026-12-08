cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2_w CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(bt_hid_dongle C CXX ASM)

pico_sdk_init()

add_executable(bt_hid_dongle
    src/main.c
    src/button.c
    src/led.c
    src/onboard_led.c
    src/hog_host.c
    src/event_log.c
    src/key_hold.c
    src/keymap.c
    src/usb_kbd.c
    src/usb_descriptors.c
)

pico_set_program_name(bt_hid_dongle "bt_hid_dongle")
pico_set_program_version(bt_hid_dongle "0.0.1")

# ログ用にUSBシリアル（CDC）を使う。UARTは使わない
# （USB_RESET=ON のときは、USBシリアルを1200bpsで開くとBOOTSELに入る＝自動リセット書き込みに使える）
pico_enable_stdio_uart(bt_hid_dongle 0)
pico_enable_stdio_usb(bt_hid_dongle 1)

target_include_directories(bt_hid_dongle PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)

target_link_libraries(bt_hid_dongle
    pico_stdlib
    hardware_pwm           # LEDの明るさ（PWM）
    pico_cyw43_arch_none   # Wi-Fi（lwIP）は使わない
    pico_btstack_cyw43     # CYW43のBluetooth
    pico_btstack_ble       # BLE（HID over GATTのホスト）
    tinyusb_device         # USBキーボード。TinyUSBをアプリ側で直接使う（記述子は usb_descriptors.c）
)

# USB経由で書き込みモード（BOOTSEL）に切り替える機能（初期値はオフ。#5）
# オンにすると、1200bpsでシリアルを開いたときの切り替えと、picotool用のリセット口（インターフェイス3番）を出す。
# VS Code の Run（picotool の -f）で、ボタンを押さずに書き込めるようになるが、
# ドングルを挿したPC上のプログラムからも、ボタンを押さずにファームウェアを書き換えられるようになる。
# オフのときは、BOOTSELボタンを押しながらUSBケーブルを挿し直して書き込む。
# オンにするとき：cmake -S . -B build -G Ninja -DUSB_RESET=ON
# 戻すとき　　　：cmake -S . -B build -G Ninja -DUSB_RESET=OFF
option(USB_RESET "USB経由で書き込みモードに切り替える機能を入れる" OFF)
if (USB_RESET)
    # TinyUSBをアプリ側で使うと、SDKはこの機能を用意しなくなるので、明示的に有効にする
    target_compile_definitions(bt_hid_dongle PRIVATE
        PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=1
        PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=1
        PICO_USB_RESET_SUPPORT_MS_OS_20_DESCRIPTOR=1
        PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF=3
    )
else()
    target_compile_definitions(bt_hid_dongle PRIVATE
        PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0
        PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0
        PICO_USB_RESET_SUPPORT_MS_OS_20_DESCRIPTOR=0
    )
endif()

# BTstack内部の詳しいログをシリアルに出す（ペアリングや接続の調査用。初期値はオフ）
# 有効にするとき：cmake -S . -B build -G Ninja -DBT_DEBUG_LOG=ON
# 戻すとき　　　：cmake -S . -B build -G Ninja -DBT_DEBUG_LOG=OFF
option(BT_DEBUG_LOG "BTstack内部の詳しいログをシリアルに出す" OFF)
if (BT_DEBUG_LOG)
    target_compile_definitions(bt_hid_dongle PRIVATE WANT_HCI_DUMP=1)
endif()

# 本体LEDで状態（つながっている台数など）を示す（初期値はオン）
# 外付けのLEDを付けていて、本体LEDの点滅が気になるときは消せる
# 消すとき：cmake -S . -B build -G Ninja -DONBOARD_LED_STATUS=OFF
option(ONBOARD_LED_STATUS "本体LEDで状態を示す" ON)
if (ONBOARD_LED_STATUS)
    target_compile_definitions(bt_hid_dongle PRIVATE ONBOARD_LED_STATUS=1)
else()
    target_compile_definitions(bt_hid_dongle PRIVATE ONBOARD_LED_STATUS=0)
endif()

# キーを押し続けたら、200msでPCには離したことにする（初期値はオフ。#35）
# 電波が途切れて「離した」が届かないとき、PCのキーリピートで同じ文字が入り続けるのを防ぐ。
# オンにすると、矢印・Home・End・PageUp・PageDown以外のキーでは、キーリピートが使えなくなる
# （長押しでの連続入力や、ゲームでのWASDの長押しなど）。シリアルの t で、再起動するまで一時的に切り替えられる
# オンにするとき：cmake -S . -B build -G Ninja -DKEY_HOLD_TIMEOUT=ON
# 戻すとき　　　：cmake -S . -B build -G Ninja -DKEY_HOLD_TIMEOUT=OFF
option(KEY_HOLD_TIMEOUT "キーの押しっぱなしを200msで離したことにする" OFF)
if (KEY_HOLD_TIMEOUT)
    target_compile_definitions(bt_hid_dongle PRIVATE KEY_HOLD_TIMEOUT=1)
else()
    target_compile_definitions(bt_hid_dongle PRIVATE KEY_HOLD_TIMEOUT=0)
endif()

# dongle.gatt から GATTデータベースのヘッダー（dongle.h）を生成する
pico_btstack_make_gatt_header(bt_hid_dongle PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/dongle.gatt)

pico_add_extra_outputs(bt_hid_dongle)
