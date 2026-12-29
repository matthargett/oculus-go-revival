// DualSense and DualSense Edge report layouts, restated as tables.
// Nothing here is copied.
//
// Checked against:
//   Linux v7.4 drivers/hid/hid-playstation.c:81-95 (ids and sizes),
//     :98-119 (button bits, Edge bits in the third button byte),
//     :139-146 and :236-242 (touch point), :173-178 (scales, pad size),
//     :245-266 (the 63-byte block), :270-316 (output reports),
//     :1050-1066 (calibration fields), :1166-1176 and :1199 (firmware and
//     pairing fields), :1575-1577 (sensor clock is a third of a microsecond)
//   AOSP android-14.0.0_r50 cts/tests/tests/hardware/res/raw/
//     sony_dualsense_bluetooth_keyeventtests_hid_generic.json (the 10-byte
//     Bluetooth report), sony_dualsense_bluetooth_keyeventtests.json
//     (byte 1 of report 0x31 is 0), sony_dualsense_usb_keyeventtests.json
// The trigger-effect bytes are not named by the kernel (they are inside its
// reserved bytes 10 to 36 of the output block). Their place, 11 bytes each
// from offsets 10 and 21, is carried over from the devices report, which
// read SDL's SDL_hidapi_ps5.c; that file was not re-read for this table.
#include "../padsim.h"

#ifndef BUTTON
#define BUTTON(b) (C_BTN + (b))
#endif

// The Bluetooth report before anything asks for calibration. Same shape
// as the DualShock 4's.
static const struct field dualsense_short_fields[] = {
    {C_LX, 1, 0, 8, 0}, {C_LY, 2, 0, 8, 0}, {C_RX, 3, 0, 8, 0}, {C_RY, 4, 0, 8, 0},
    {C_HAT, 5, 0, 4, 0},
    {BUTTON(B_WEST), 5, 4, 1, 0}, {BUTTON(B_SOUTH), 5, 5, 1, 0},
    {BUTTON(B_EAST), 5, 6, 1, 0}, {BUTTON(B_NORTH), 5, 7, 1, 0},
    {BUTTON(B_L1), 6, 0, 1, 0}, {BUTTON(B_R1), 6, 1, 1, 0},
    {BUTTON(B_L2), 6, 2, 1, 0}, {BUTTON(B_R2), 6, 3, 1, 0},
    {BUTTON(B_SELECT), 6, 4, 1, 0}, {BUTTON(B_START), 6, 5, 1, 0},
    {BUTTON(B_L3), 6, 6, 1, 0}, {BUTTON(B_R3), 6, 7, 1, 0},
    {BUTTON(B_SYS), 7, 0, 1, 0}, {BUTTON(B_PAD), 7, 1, 1, 0},
    {C_COUNTER, 7, 2, 6, 0},
    {C_LT, 8, 0, 8, 0}, {C_RT, 9, 0, 8, 0},
};

// The full block, `o` bytes into the report. `status` is the battery
// byte: level in the low half, charging state in the high half.
#define DUALSENSE_BLOCK(o, status) \
    {C_LX, (o), 0, 8, 0}, {C_LY, (o) + 1, 0, 8, 0}, \
    {C_RX, (o) + 2, 0, 8, 0}, {C_RY, (o) + 3, 0, 8, 0}, \
    {C_LT, (o) + 4, 0, 8, 0}, {C_RT, (o) + 5, 0, 8, 0}, \
    {C_COUNTER, (o) + 6, 0, 8, 0}, \
    {C_HAT, (o) + 7, 0, 4, 0}, \
    {BUTTON(B_WEST), (o) + 7, 4, 1, 0}, {BUTTON(B_SOUTH), (o) + 7, 5, 1, 0}, \
    {BUTTON(B_EAST), (o) + 7, 6, 1, 0}, {BUTTON(B_NORTH), (o) + 7, 7, 1, 0}, \
    {BUTTON(B_L1), (o) + 8, 0, 1, 0}, {BUTTON(B_R1), (o) + 8, 1, 1, 0}, \
    {BUTTON(B_L2), (o) + 8, 2, 1, 0}, {BUTTON(B_R2), (o) + 8, 3, 1, 0}, \
    {BUTTON(B_SELECT), (o) + 8, 4, 1, 0}, {BUTTON(B_START), (o) + 8, 5, 1, 0}, \
    {BUTTON(B_L3), (o) + 8, 6, 1, 0}, {BUTTON(B_R3), (o) + 8, 7, 1, 0}, \
    {BUTTON(B_SYS), (o) + 9, 0, 1, 0}, {BUTTON(B_PAD), (o) + 9, 1, 1, 0}, \
    {BUTTON(B_MUTE), (o) + 9, 2, 1, 0}, \
    {C_GX, (o) + 15, 0, 16, 0}, {C_GY, (o) + 17, 0, 16, 0}, {C_GZ, (o) + 19, 0, 16, 0}, \
    {C_AX, (o) + 21, 0, 16, 0}, {C_AY, (o) + 23, 0, 16, 0}, {C_AZ, (o) + 25, 0, 16, 0}, \
    {C_STAMP, (o) + 27, 0, 32, 0}, \
    {C_T0_ID, (o) + 32, 0, 7, 0}, {C_T0_UP, (o) + 32, 7, 1, 0}, \
    {C_T0_X, (o) + 33, 0, 12, 0}, {C_T0_Y, (o) + 34, 4, 12, 0}, \
    {C_T1_ID, (o) + 36, 0, 7, 0}, {C_T1_UP, (o) + 36, 7, 1, 0}, \
    {C_T1_X, (o) + 37, 0, 12, 0}, {C_T1_Y, (o) + 38, 4, 12, 0}, \
    {C_CONST, (o) + 52, 0, 8, (status)}
#define EDGE_EXTRA(o) \
    {BUTTON(B_FN1), (o) + 9, 4, 1, 0}, {BUTTON(B_FN2), (o) + 9, 5, 1, 0}, \
    {BUTTON(B_PADDLE_L), (o) + 9, 6, 1, 0}, {BUTTON(B_PADDLE_R), (o) + 9, 7, 1, 0}

static const struct field dualsense_usb_fields[] = {DUALSENSE_BLOCK(1, 0x18)};
static const struct field dualsense_bt_fields[] = {DUALSENSE_BLOCK(2, 0x08)};
static const struct field edge_bt_fields[] = {DUALSENSE_BLOCK(2, 0x08), EDGE_EXTRA(2)};

#define DUALSENSE_SENSORS .touch_w = 1920, .touch_h = 1080, .gyro_per_dps = 16, \
    .accel_per_g = 8192, .stamp_num = 3, .stamp_den = 1
#define FIELDS(t) .fields = (t), .count = sizeof(t) / sizeof *(t)

static const struct layout dualsense_short = {
    .name = "0x01", .id = 0x01, .size = 10, .hat = HAT_0_7, FIELDS(dualsense_short_fields),
};
static const struct layout dualsense_usb = {
    .name = "0x01", .id = 0x01, .size = 64, .hat = HAT_0_7, DUALSENSE_SENSORS,
    FIELDS(dualsense_usb_fields),
};
static const struct layout dualsense_bt = {
    .name = "0x31", .id = 0x31, .size = 78, .crc_seed = 0xa1, .hat = HAT_0_7,
    DUALSENSE_SENSORS, FIELDS(dualsense_bt_fields),
};
static const struct layout edge_bt = {
    .name = "0x31", .id = 0x31, .size = 78, .crc_seed = 0xa1, .hat = HAT_0_7,
    DUALSENSE_SENSORS, FIELDS(edge_bt_fields),
};

// Same nominal calibration as the DualShock 4 table, in this pad's field
// order: every gyro axis as plus then minus.
#define DS_LE16(v) (uint8_t)((v) & 0xff), (uint8_t)(((v) >> 8) & 0xff)
static const uint8_t dualsense_calibration[] = {
    0x05, DS_LE16(0), DS_LE16(0), DS_LE16(0),
    DS_LE16(8640), DS_LE16(-8640), DS_LE16(8640), DS_LE16(-8640), DS_LE16(8640), DS_LE16(-8640),
    DS_LE16(540), DS_LE16(540),
    DS_LE16(8192), DS_LE16(-8192), DS_LE16(8192), DS_LE16(-8192), DS_LE16(8192), DS_LE16(-8192),
};
static const uint8_t dualsense_pairing[] = {0x09};
static const uint8_t dualsense_firmware[] = {
    0x20, 'p', 'a', 'd', 's', 'i', 'm', 0, 0, 0, 0, 0,
    's', 'i', 'm', 0, 0, 0, 0, 0,
};
// The last four bytes are a checksum on Bluetooth. They are filled on USB
// too, where nothing reads them.
static const struct feature dualsense_features[] = {
    {0x05, 41, 0xa3, 0, dualsense_calibration, sizeof dualsense_calibration},
    {0x09, 20, 0xa3, 1, dualsense_pairing, sizeof dualsense_pairing},
    {0x20, 64, 0xa3, 0, dualsense_firmware, sizeof dualsense_firmware},
};

#define DUALSENSE_OUTPUT(o) \
    {"flags0", (o), 1}, {"flags1", (o) + 1, 1}, \
    {"weak", (o) + 2, 1}, {"strong", (o) + 3, 1}, {"mute-light", (o) + 8, 1}, \
    {"right-trigger", (o) + 10, 11}, {"left-trigger", (o) + 21, 11}, \
    {"flags2", (o) + 38, 1}, {"player-lights", (o) + 43, 1}, \
    {"red", (o) + 44, 1}, {"green", (o) + 45, 1}, {"blue", (o) + 46, 1}
static const struct outfield dualsense_bt_outfields[] = {
    {"sequence", 1, 1}, {"tag", 2, 1}, DUALSENSE_OUTPUT(3),
};
static const struct outfield dualsense_usb_outfields[] = {DUALSENSE_OUTPUT(1)};
static const struct output dualsense_bt_outputs[] = {
    {0x31, 0xa2, dualsense_bt_outfields,
     sizeof dualsense_bt_outfields / sizeof *dualsense_bt_outfields},
};
static const struct output dualsense_usb_outputs[] = {
    {0x02, 0, dualsense_usb_outfields,
     sizeof dualsense_usb_outfields / sizeof *dualsense_usb_outfields},
};
