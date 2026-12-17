/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Compile against packed structs read from an upstream Linux source file.
 * No device access. Only little-endian hosts and targets are supported. */
#include <assert.h>
#include <string.h>
#include <zlib.h>
#include "gamepad.h"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error Expected a little-endian target
#endif
typedef uint16_t __le16;
typedef uint32_t __le32;
#ifndef __packed
#define __packed __attribute__((packed))
#endif
/* RECORDS */

_Static_assert(sizeof(struct dualsense_input_report) == 63, "DualSense input");
_Static_assert(sizeof(struct dualshock4_input_report_usb) == USB_SIZE, "DS4 USB");
_Static_assert(sizeof(struct dualshock4_input_report_bt) == BT_SIZE, "DS4 BT");
_Static_assert(sizeof(struct dualshock4_output_report_usb) == 32, "DS4 output USB");
_Static_assert(sizeof(struct dualshock4_output_report_bt) == BT_SIZE, "DS4 output BT");
_Static_assert(sizeof(struct dualsense_output_report_usb) == 63, "DualSense output USB");
_Static_assert(sizeof(struct dualsense_output_report_bt) == BT_SIZE, "DualSense output BT");

static uint32_t crc(uint8_t seed, uint8_t *packet) {
    return crc32(crc32(0, &seed, 1), packet, BT_SIZE - 4);
}

static void check(enum model model, bool bt) {
    uint8_t data[BT_SIZE] = {0};
    size_t length = bt ? BT_SIZE : USB_SIZE;
    data[0] = bt ? (model == DS4 ? 0x11 : 0x31) : 1;
    if (model == DS4) {
        struct dualshock4_input_report_common report = {
            .buttons = {0x28, 0, 2}, .z = 77, .gyro = {91}, .accel = {123}, .sensor_timestamp = 700
        };
        struct dualshock4_touch_report touch = {.points = {{.x_lo = 84, .y_hi = 8}, {.contact = 128}}};
        if (bt) {
            struct dualshock4_input_report_bt wire = {.report_id = 0x11, .common = report,
                .num_touch_reports = 1, .touch_reports = {touch}};
            memcpy(data, &wire, sizeof wire);
        } else {
            struct dualshock4_input_report_usb wire = {.report_id = 1, .common = report,
                .num_touch_reports = 1, .touch_reports = {touch}};
            memcpy(data, &wire, sizeof wire);
        }
    } else {
        struct dualsense_input_report report = {
            .buttons = {0x28, 0, 2}, .z = 77, .gyro = {91}, .accel = {123}, .sensor_timestamp = 700,
            .points = {{.x_lo = 84, .y_hi = 8}, {.contact = 128}}
        };
        memcpy(data + (bt ? 2 : 1), &report, sizeof report);
    }
    if (bt) {
        uint32_t sum = crc(0xa1, data);
        memcpy(data + length - 4, &sum, 4);
    }
    struct sample sample;
    struct attitude attitude = {0};
    struct gamepad pad = {0};
    assert(decode(model, bt, data, length, &sample));
    assert(sample.count == 1 && sample.pressed);
    assert(sample.finger[0].x == 84 && sample.finger[0].y == 128);
    assert(read_gamepad(model, bt, data, length, &attitude, &pad));
    assert(pad.buttons == ((1 << CROSS) | (1 << TOUCH)));
    assert(pad.gyro[0] == 91 && pad.accel[0] == 123 && pad.axis[TRIGGER_L] == 77);
    assert(attitude.ticks == 700);

    size_t n = rumble_packet(model, bt, 0, 77, 33, data);
    size_t off;
    if (model == DS4) {
        off = bt ? offsetof(struct dualshock4_output_report_bt, common.motor_right)
                 : offsetof(struct dualshock4_output_report_usb, common.motor_right);
    } else {
        off = bt ? offsetof(struct dualsense_output_report_bt, common.motor_right)
                 : offsetof(struct dualsense_output_report_usb, common.motor_right);
    }
    assert(n == (bt ? BT_SIZE : model == DS4 ? 32 : 63));
    assert(data[off] == 33 && data[off + 1] == 77);
    if (bt) {
        uint32_t sum = crc(0xa2, data);
        assert(memcmp(data + n - 4, &sum, 4) == 0);
    }
}

int main(void) {
    check(DS4, false);
    check(DS4, true);
    check(DUALSENSE, false);
    check(DUALSENSE, true);
    return 0;
}
