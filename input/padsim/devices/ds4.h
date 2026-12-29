// DualShock 4 report layouts, restated as tables. Nothing here is copied.
//
// Checked against:
//   Linux v7.4 drivers/hid/hid-playstation.c:335-401 (ids, sizes, pad size),
//     :454-506 (touch point, common block, USB and Bluetooth input reports),
//     :508-536 (output reports), :2003-2033 (calibration fields),
//     :77-79 (checksum seed bytes)
//   the project's Linux 4.4.302 drivers/hid/hid-sony.c:484-489 (offsets),
//     :888-1081 (the parser this simulator has to satisfy on the lab kernel),
//     :1475-1608 (calibration request and arithmetic), :2343-2400 (address)
//   AOSP android-14.0.0_r50 cts/tests/tests/hardware/res/raw/
//     sony_dualshock4_bluetooth_keyeventtests.json and
//     sony_dualshock4_toucheventtests.json (byte 1 of report 0x11 is 0xc0;
//     an untouched contact is 0x80; the hat rests at 8);
//     sony_dualshock4_bluetooth_register.json (its descriptor declares
//     feature 0x02 with 37 bytes beside 0x05 with 41)
#include "../padsim.h"

#define BUTTON(b) (C_BTN + (b))

// The block both transports share, `o` bytes into the report.
#define DS4_COMMON(o) \
    {C_LX, (o), 0, 8, 0}, {C_LY, (o) + 1, 0, 8, 0}, \
    {C_RX, (o) + 2, 0, 8, 0}, {C_RY, (o) + 3, 0, 8, 0}, \
    {C_HAT, (o) + 4, 0, 4, 0}, \
    {BUTTON(B_WEST), (o) + 4, 4, 1, 0}, {BUTTON(B_SOUTH), (o) + 4, 5, 1, 0}, \
    {BUTTON(B_EAST), (o) + 4, 6, 1, 0}, {BUTTON(B_NORTH), (o) + 4, 7, 1, 0}, \
    {BUTTON(B_L1), (o) + 5, 0, 1, 0}, {BUTTON(B_R1), (o) + 5, 1, 1, 0}, \
    {BUTTON(B_L2), (o) + 5, 2, 1, 0}, {BUTTON(B_R2), (o) + 5, 3, 1, 0}, \
    {BUTTON(B_SELECT), (o) + 5, 4, 1, 0}, {BUTTON(B_START), (o) + 5, 5, 1, 0}, \
    {BUTTON(B_L3), (o) + 5, 6, 1, 0}, {BUTTON(B_R3), (o) + 5, 7, 1, 0}, \
    {BUTTON(B_SYS), (o) + 6, 0, 1, 0}, {BUTTON(B_PAD), (o) + 6, 1, 1, 0}, \
    {C_COUNTER, (o) + 6, 2, 6, 0}, \
    {C_LT, (o) + 7, 0, 8, 0}, {C_RT, (o) + 8, 0, 8, 0}

// Sensors, battery and touch follow the common block in the long reports.
// Frame 0 always carries the current contacts: the 4.4 driver reads one
// frame even when the count is 0 (hid-sony.c:1033-1036). Later frames are
// marked untouched.
#define DS4_REST(o) \
    {C_STAMP, (o) + 9, 0, 16, 0}, \
    {C_GX, (o) + 12, 0, 16, 0}, {C_GY, (o) + 14, 0, 16, 0}, {C_GZ, (o) + 16, 0, 16, 0}, \
    {C_AX, (o) + 18, 0, 16, 0}, {C_AY, (o) + 20, 0, 16, 0}, {C_AZ, (o) + 22, 0, 16, 0}, \
    {C_CONST, (o) + 32, 0, 8, 1}, \
    {C_TSTAMP, (o) + 33, 0, 8, 0}, \
    {C_T0_ID, (o) + 34, 0, 7, 0}, {C_T0_UP, (o) + 34, 7, 1, 0}, \
    {C_T0_X, (o) + 35, 0, 12, 0}, {C_T0_Y, (o) + 36, 4, 12, 0}, \
    {C_T1_ID, (o) + 38, 0, 7, 0}, {C_T1_UP, (o) + 38, 7, 1, 0}, \
    {C_T1_X, (o) + 39, 0, 12, 0}, {C_T1_Y, (o) + 40, 4, 12, 0}, \
    DS4_IDLE_FRAME((o) + 42), DS4_IDLE_FRAME((o) + 51)
#define DS4_IDLE_FRAME(at) {C_CONST, (at) + 1, 0, 8, 0x80}, {C_CONST, (at) + 5, 0, 8, 0x80}

// Bluetooth before a calibration request: sticks, hat, buttons, triggers.
static const struct field ds4_short_fields[] = {DS4_COMMON(1)};

// Bluetooth after it. Byte 1 says "HID data, checksum present".
// Status byte: battery level 8, no cable.
static const struct field ds4_bt_fields[] = {
    {C_CONST, 1, 0, 8, 0xc0}, DS4_COMMON(3),
    {C_CONST, 32, 0, 8, 0x08},
    DS4_REST(3), DS4_IDLE_FRAME(3 + 60), // Bluetooth has a fourth frame
};

// USB. Status byte: battery level 8, cable present.
static const struct field ds4_usb_fields[] = {
    DS4_COMMON(1),
    {C_CONST, 30, 0, 8, 0x18},
    DS4_REST(1),
};

// Scales are the simulator's own nominal ones. The calibration answers
// below are written so that the kernel's arithmetic turns them into its
// fixed units: 1024 per degree per second, 8192 per g.
#define DS4_SENSORS .touch_w = 1920, .touch_h = 942, .gyro_per_dps = 16, \
    .accel_per_g = 8192, .stamp_num = 3, .stamp_den = 16

static const struct layout ds4_short = {
    .name = "0x01", .id = 0x01, .size = 10, .hat = HAT_0_7,
    .fields = ds4_short_fields, .count = sizeof ds4_short_fields / sizeof *ds4_short_fields,
};
static const struct layout ds4_bt = {
    .name = "0x11", .id = 0x11, .size = 78, .crc_seed = 0xa1, .hat = HAT_0_7, DS4_SENSORS,
    .fields = ds4_bt_fields, .count = sizeof ds4_bt_fields / sizeof *ds4_bt_fields,
};
static const struct layout ds4_usb = {
    .name = "0x01", .id = 0x01, .size = 64, .hat = HAT_0_7, DS4_SENSORS,
    .fields = ds4_usb_fields, .count = sizeof ds4_usb_fields / sizeof *ds4_usb_fields,
};

// Calibration: three gyro biases, six gyro references, two speed
// references, six accelerometer references, all little-endian 16 bit.
// With references of +-8640 at 540 degrees per second the driver computes
// 1080 * 1024 * raw / 17280 = 64 * raw, and with +-8192 the accelerometer
// passes through. Bluetooth groups the gyro references plus, plus, plus,
// minus, minus, minus; USB alternates them.
#define LE16(v) (uint8_t)((v) & 0xff), (uint8_t)(((v) >> 8) & 0xff)
#define GYRO_PLUS LE16(8640)
#define GYRO_MINUS LE16(-8640)
#define SPEEDS LE16(540), LE16(540)
#define ACCEL_REFERENCES LE16(8192), LE16(-8192), LE16(8192), LE16(-8192), LE16(8192), LE16(-8192)
static const uint8_t ds4_calibration_bt[] = {
    0x05, LE16(0), LE16(0), LE16(0),
    GYRO_PLUS, GYRO_PLUS, GYRO_PLUS, GYRO_MINUS, GYRO_MINUS, GYRO_MINUS,
    SPEEDS, ACCEL_REFERENCES,
};
static const uint8_t ds4_calibration_usb[] = {
    0x02, LE16(0), LE16(0), LE16(0),
    GYRO_PLUS, GYRO_MINUS, GYRO_PLUS, GYRO_MINUS, GYRO_PLUS, GYRO_MINUS,
    SPEEDS, ACCEL_REFERENCES,
};
// Build date and time as text, then version words. The text says what
// this is, so a dump of the report cannot pass for a real pad's.
static const uint8_t ds4_firmware[] = {
    0xa3, 'p', 'a', 'd', 's', 'i', 'm', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    's', 'i', 'm', 'u', 'l', 'a', 't', 'e', 'd',
};
static const uint8_t ds4_address_usb[] = {0x81};
static const uint8_t ds4_pairing[] = {0x12};

// Over Bluetooth the pad's descriptor has both calibration reports, and
// the 4.4 driver says of 0x02 that asking for it also starts report 0x11
// (hid-sony.c:1488-1491) while it asks for 0x05 itself. Both are answered
// and either starts the long report (`wake` in devices.c). What a real
// pad puts into 0x02 on this transport is in no source read: the answer
// here is the USB table at the declared size, without a checksum.
static const struct feature ds4_bt_features[] = {
    {0x02, 37, 0, 0, ds4_calibration_usb, sizeof ds4_calibration_usb},
    {0x05, 41, 0xa3, 0, ds4_calibration_bt, sizeof ds4_calibration_bt},
    {0xa3, 49, 0, 0, ds4_firmware, sizeof ds4_firmware},
};
static const struct feature ds4_usb_features[] = {
    {0x02, 37, 0, 0, ds4_calibration_usb, sizeof ds4_calibration_usb},
    {0xa3, 49, 0, 0, ds4_firmware, sizeof ds4_firmware},
    {0x81, 7, 0, 1, ds4_address_usb, sizeof ds4_address_usb},
    {0x12, 16, 0, 1, ds4_pairing, sizeof ds4_pairing},
};

// Rumble and light bar. `o` is where the shared block starts.
#define DS4_OUTPUT(o) \
    {"flags", (o), 1}, {"weak", (o) + 3, 1}, {"strong", (o) + 4, 1}, \
    {"red", (o) + 5, 1}, {"green", (o) + 6, 1}, {"blue", (o) + 7, 1}, \
    {"blink-on", (o) + 8, 1}, {"blink-off", (o) + 9, 1}
static const struct outfield ds4_bt_outfields[] = {{"control", 1, 1}, DS4_OUTPUT(3)};
static const struct outfield ds4_usb_outfields[] = {DS4_OUTPUT(1)};
static const struct output ds4_bt_outputs[] = {
    {0x11, 0xa2, ds4_bt_outfields, sizeof ds4_bt_outfields / sizeof *ds4_bt_outfields},
};
static const struct output ds4_usb_outputs[] = {
    {0x05, 0, ds4_usb_outfields, sizeof ds4_usb_outfields / sizeof *ds4_usb_outfields},
};
