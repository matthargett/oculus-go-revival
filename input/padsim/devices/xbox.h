// Xbox Series and Xbox One S controllers, restated as tables. Nothing here
// is copied.
//
// Bluetooth (HID). Checked against:
//   AOSP android-14.0.0_r50 cts/tests/tests/hardware/res/raw/
//     microsoft_xbox2020_register.json and microsoft_xboxones_register.json
//     (the report descriptors, walked by test/hidwalk.py),
//     microsoft_xbox2020_keyeventtests.json, ..._motioneventtests.json,
//     microsoft_xboxones_keyeventtests.json, ..._motioneventtests.json
//     (which bit is which button; the hat rests at 0 and counts 1 to 8;
//     the Xbox button of 045e:02fd in its own report 0x02)
//   Linux v7.4 drivers/hid/hid-microsoft.c:50-57 (the rumble report)
//
// USB (not HID: the wire protocol is not simulated). The clone presents the
// input device that the kernel's driver registers. Checked against:
//   Linux v7.4 drivers/input/joystick/xpad.c:134 (name and flags of
//     045e:0b12), :428-470 (button and axis lists), :1912-1940 (ranges),
//     :1982-2032 (which lists a Series pad gets), :1110 (Share is KEY_RECORD)
#include "../padsim.h"

#ifndef BUTTON
#define BUTTON(b) (C_BTN + (b))
#endif

#define XBOX_BT_COMMON \
    {C_LX, 1, 0, 16, 0}, {C_LY, 3, 0, 16, 0}, {C_RX, 5, 0, 16, 0}, {C_RY, 7, 0, 16, 0}, \
    {C_LT, 9, 0, 10, 0}, {C_RT, 11, 0, 10, 0}, \
    {C_HAT, 13, 0, 4, 0}, \
    {BUTTON(B_SOUTH), 14, 0, 1, 0}, {BUTTON(B_EAST), 14, 1, 1, 0}, \
    {BUTTON(B_WEST), 14, 3, 1, 0}, {BUTTON(B_NORTH), 14, 4, 1, 0}, \
    {BUTTON(B_L1), 14, 6, 1, 0}, {BUTTON(B_R1), 14, 7, 1, 0}, \
    {BUTTON(B_START), 15, 3, 1, 0}, \
    {BUTTON(B_L3), 15, 5, 1, 0}, {BUTTON(B_R3), 15, 6, 1, 0}

// 045e:0b13. View and the Xbox button are ordinary buttons; Share is the
// consumer-page bit in the last byte.
static const struct field xbox_series_fields[] = {
    XBOX_BT_COMMON,
    {BUTTON(B_SELECT), 15, 2, 1, 0}, {BUTTON(B_SYS), 15, 4, 1, 0},
    {BUTTON(B_SHARE), 16, 0, 1, 0},
};
// 045e:02fd. View is the consumer-page bit. The Xbox button travels in
// report 0x02, which is sent only when that button changes.
static const struct field xbox_one_fields[] = {
    XBOX_BT_COMMON,
    {BUTTON(B_SELECT), 16, 0, 1, 0},
};
static const struct field xbox_one_system_fields[] = {{BUTTON(B_SYS), 1, 0, 1, 0}};

static const struct layout xbox_series = {
    .name = "0x01", .id = 0x01, .size = 17, .hat = HAT_1_8,
    .fields = xbox_series_fields,
    .count = sizeof xbox_series_fields / sizeof *xbox_series_fields,
};
static const struct layout xbox_one = {
    .name = "0x01", .id = 0x01, .size = 17, .hat = HAT_1_8,
    .fields = xbox_one_fields, .count = sizeof xbox_one_fields / sizeof *xbox_one_fields,
};
static const struct layout xbox_one_system = {
    .name = "0x02", .id = 0x02, .size = 2,
    .fields = xbox_one_system_fields, .count = 1,
};

// Magnitudes are 0 to 100.
static const struct outfield xbox_outfields[] = {
    {"enable", 1, 1}, {"left-trigger", 2, 1}, {"right-trigger", 3, 1},
    {"strong", 4, 1}, {"weak", 5, 1}, {"duration", 6, 1}, {"delay", 7, 1}, {"loops", 8, 1},
};
static const struct output xbox_outputs[] = {
    {0x03, 0, xbox_outfields, sizeof xbox_outfields / sizeof *xbox_outfields},
};

// The USB clone. Codes are Linux input event codes.
static const struct evkey xbox_usb_keys[] = {
    {B_SOUTH, 0x130}, {B_EAST, 0x131}, {B_WEST, 0x133}, {B_NORTH, 0x134},
    {B_START, 0x13b}, {B_SELECT, 0x13a}, {B_L3, 0x13d}, {B_R3, 0x13e},
    {B_L1, 0x136}, {B_R1, 0x137}, {B_SYS, 0x13c},
    {B_SHARE, 167},
};
static const struct evabs xbox_usb_abs[] = {
    {E_LX, 0x00, -32768, 32767, 16, 128}, {E_LY, 0x01, -32768, 32767, 16, 128},
    {E_RX, 0x03, -32768, 32767, 16, 128}, {E_RY, 0x04, -32768, 32767, 16, 128},
    {E_HAT_X, 0x10, -1, 1, 0, 0}, {E_HAT_Y, 0x11, -1, 1, 0, 0},
    {E_LT, 0x02, 0, 1023, 0, 0}, {E_RT, 0x05, 0, 1023, 0, 0},
};
static const struct evnode xbox_usb_nodes[] = {
    {"", false, xbox_usb_keys, sizeof xbox_usb_keys / sizeof *xbox_usb_keys,
     xbox_usb_abs, sizeof xbox_usb_abs / sizeof *xbox_usb_abs},
};
