// Steam Controller (2026), as the input devices that the upstream kernel
// driver registers. This is a clone of the driver's view: no report
// descriptor for the device is published in any source read, so its HID
// reports are not simulated. Nothing here is copied.
//
// Checked against:
//   Linux v7.4 drivers/hid/hid-steam.c:66-85 (ranges, fuzz, sensor units),
//     :1122-1156 (names and key list), :1159-1204 (axis ranges),
//     :1273-1314 (the motion sensor device), :2393-2437 (which key and axis
//     each report field feeds, and their signs), :2460-2476 (an untouched
//     pad reads 0, 0)
//   Linux v7.3 include/uapi/linux/input-event-codes.h:600-608 (d-pad and
//     grip key codes), :882-887 (the hat axis codes)
//   Linux v7.4 drivers/hid/hid-ids.h:1420-1423 (28de:1302 wired, 1303
//     Bluetooth LE, 1304 puck, 1305 receiver)
// Not taken from the source, because the driver does not say: which way is
// up on the pads and the accelerometer, and the unit of the sensor clock.
// The clone uses up-positive pads, 1 g on the Y axis at rest, and
// microseconds, as the kernel's DualShock 4 driver does.
#include "../padsim.h"

static const struct evkey steam_keys[] = {
    {B_SOUTH, 0x130}, {B_EAST, 0x131}, {B_WEST, 0x133}, {B_NORTH, 0x134},
    {B_L1, 0x136}, {B_R1, 0x137}, {B_L2, 0x138}, {B_R2, 0x139},
    {B_SELECT, 0x13a}, {B_START, 0x13b}, {B_SYS, 0x13c},
    {B_L3, 0x13d}, {B_R3, 0x13e},
    {K_DPAD_UP, 0x220}, {K_DPAD_DOWN, 0x221}, {K_DPAD_LEFT, 0x222}, {K_DPAD_RIGHT, 0x223},
    {B_GRIP_L, 0x224}, {B_GRIP_R, 0x225}, {B_GRIP_L2, 0x226}, {B_GRIP_R2, 0x227},
    {B_QAM, 0x126}, {B_PAD, 0x121}, {B_PAD2, 0x122},
};
// The legacy uinput setup cannot carry an axis resolution, so the
// driver's resolutions (:1178-1204, :1302-1314) are absent from the clone.
static const struct evabs steam_abs[] = {
    {E_LX, 0x00, -32767, 32767, 0, 0}, {E_LY, 0x01, -32767, 32767, 0, 0},
    {E_RX, 0x03, -32767, 32767, 0, 0}, {E_RY, 0x04, -32767, 32767, 0, 0},
    {E_PAD0_X, 0x10, -32767, 32767, 256, 0}, {E_PAD0_Y, 0x11, -32767, 32767, 256, 0},
    {E_PAD1_X, 0x12, -32767, 32767, 256, 0}, {E_PAD1_Y, 0x13, -32767, 32767, 256, 0},
    {E_RT, 0x14, 0, 32767, 0, 0}, {E_LT, 0x15, 0, 32767, 0, 0},
};
static const struct evabs steam_sensor_abs[] = {
    {E_AX, 0x00, -32768, 32768, 128, 0}, {E_AY, 0x01, -32768, 32768, 128, 0},
    {E_AZ, 0x02, -32768, 32768, 128, 0},
    {E_GX, 0x03, -32768, 32768, 0, 0}, {E_GY, 0x04, -32768, 32768, 0, 0},
    {E_GZ, 0x05, -32768, 32768, 0, 0},
};
static const struct evnode steam_nodes[] = {
    {"", false, steam_keys, sizeof steam_keys / sizeof *steam_keys,
     steam_abs, sizeof steam_abs / sizeof *steam_abs},
    {" Motion Sensors", true, NULL, 0,
     steam_sensor_abs, sizeof steam_sensor_abs / sizeof *steam_sensor_abs},
};
