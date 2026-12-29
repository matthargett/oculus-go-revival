// Host tests of the tables, the packer, the timelines and the mode parser.
// The report bytes are checked a second way in run.py, by a decoder that
// reads only the fetched HID descriptors.
#undef NDEBUG
#include "../padsim.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MS 1000ull

static const struct layout *layouts_of(const struct device *device, unsigned index) {
    const struct layout *all[3] = {device->basic, device->full, device->system};
    return all[index];
}

static void test_crc(void) {
    // The standard check value of CRC-32, with the first byte as the seed.
    assert(crc32_seeded('1', (const uint8_t *)"23456789", 8) == 0xcbf43926);
    assert(crc32_seeded(0xa1, NULL, 0) != crc32_seeded(0xa2, NULL, 0));
}

static void test_bits(void) {
    uint8_t bytes[8] = {0};
    put_bits(bytes, 1, 4, 12, 0xabc);
    assert(bytes[0] == 0 && bytes[1] == 0xc0 && bytes[2] == 0xab && bytes[3] == 0);
    assert(get_bits(bytes, 1, 4, 12) == 0xabc);
    memset(bytes, 0xff, sizeof bytes);
    put_bits(bytes, 2, 2, 6, 0);
    assert(bytes[2] == 0x03 && bytes[1] == 0xff && bytes[3] == 0xff);
    put_bits(bytes, 4, 0, 32, 0x12345678);
    assert(bytes[4] == 0x78 && bytes[7] == 0x12 && get_bits(bytes, 4, 0, 32) == 0x12345678);
}

static void test_sine(void) {
    const double pi = 3.14159265358979323846;
    assert(sine(0) == 0 && sine(0x4000) == 32767 && sine(0x8000) == 0 && sine(0xc000) == -32767);
    for (uint32_t turn = 0; turn < 65536; turn += 7) {
        double exact = 32767 * sin(2 * pi * turn / 65536);
        assert(fabs(sine(turn) - exact) < 4);
    }
}

// No field may leave its report, touch the checksum, or share a bit.
static void test_layout_shape(void) {
    for (unsigned d = 0; d < device_count; d++)
        for (unsigned l = 0; l < 3; l++) {
            const struct layout *layout = layouts_of(&devices[d], l);
            uint8_t used[REPORT_MAX] = {0};
            if (!layout) continue;
            assert(layout->size <= REPORT_MAX && layout->size >= 2);
            unsigned end = (layout->size - (layout->crc_seed ? 4u : 0u)) * 8;
            for (unsigned f = 0; f < layout->count; f++) {
                const struct field *field = &layout->fields[f];
                unsigned start = field->byte * 8u + field->bit;
                assert(field->byte >= 1 && field->bit < 8 && field->width >= 1);
                assert(start + field->width <= end);
                for (unsigned bit = start; bit < start + field->width; bit++) {
                    assert(!(used[bit >> 3] >> (bit & 7) & 1));
                    used[bit >> 3] |= (uint8_t)(1u << (bit & 7));
                }
            }
        }
}

// A second statement of how each control is scaled, written from the
// device documentation and not from pack.c.
static uint32_t expected(const struct layout *layout, const struct field *field,
                         const struct pad_state *s) {
    static const uint8_t sony_hat[16] = {8, 0, 2, 1, 4, 8, 3, 2, 6, 7, 8, 0, 5, 6, 4, 8};
    unsigned c = field->control;
    uint32_t full = field->width == 32 ? 0xffffffff : (1u << field->width) - 1;
    const int16_t *sticks[4] = {&s->lx, &s->ly, &s->rx, &s->ry};
    if (c >= C_BTN) return (s->buttons & 1u << (c - C_BTN)) != 0;
    if (c == C_CONST) return field->value;
    if (c >= C_LX && c <= C_RY) {
        double v = *sticks[c - C_LX] / 32767.0, centre = (full + 1) / 2;
        // Rounded towards the centre, so that the two halves mirror.
        return (uint32_t)(centre + trunc(v < 0 ? v * centre : v * (centre - 1)));
    }
    if (c == C_LT || c == C_RT) return (uint32_t)((c == C_LT ? s->lt : s->rt) * (uint64_t)full / 32767);
    if (c == C_HAT) {
        uint32_t sony = sony_hat[s->dpad];
        return layout->hat == HAT_1_8 ? (sony + 1) % 9 : sony;
    }
    if (c == C_COUNTER || c == C_TSTAMP) return s->seq & full;
    if (c == C_STAMP) return (uint32_t)(s->us * layout->stamp_num / layout->stamp_den) & full;
    if (c >= C_GX && c <= C_GZ)
        return (uint32_t)(s->gyro[c - C_GX] * (int)layout->gyro_per_dps / 1000) & full;
    if (c >= C_AX && c <= C_AZ)
        return (uint32_t)(s->accel[c - C_AX] * (int)layout->accel_per_g / 1000) & full;
    const struct contact *t = &s->touch[c >= C_T1_ID];
    switch (c) {
    case C_T0_ID: case C_T1_ID: return t->id;
    case C_T0_UP: case C_T1_UP: return !t->down;
    case C_T0_X: case C_T1_X: return (uint32_t)((uint64_t)t->x * (layout->touch_w - 1u) / 65535);
    default: return (uint32_t)((uint64_t)t->y * (layout->touch_h - 1u) / 65535);
    }
}

static void check_pack(const struct layout *layout, const struct pad_state *state) {
    uint8_t report[REPORT_MAX], want[REPORT_MAX] = {0};
    memset(report, 0xee, sizeof report);
    pack_report(layout, state, report);
    want[0] = layout->id;
    for (unsigned f = 0; f < layout->count; f++) {
        const struct field *field = &layout->fields[f];
        uint64_t value = (uint64_t)expected(layout, field, state) << field->bit;
        for (unsigned i = 0; i < 5; i++)
            if (field->byte + i < REPORT_MAX) want[field->byte + i] |= (uint8_t)(value >> (8 * i));
    }
    if (layout->crc_seed) {
        uint32_t crc = crc32_seeded(layout->crc_seed, want, layout->size - 4u);
        for (unsigned i = 0; i < 4; i++) want[layout->size - 4 + i] = (uint8_t)(crc >> (8 * i));
    }
    assert(!memcmp(report, want, layout->size));
}

static void test_packing(void) {
    struct pad_state states[64];
    unsigned count = 0;
    memset(states, 0, sizeof states);
    states[count++].accel[1] = 1000;
    for (unsigned b = 0; b < B_COUNT; b++) states[count++].buttons = 1u << b;
    for (uint8_t dpad = 1; dpad < 16; dpad++) states[count++].dpad = dpad;
    states[count].lx = 32767, states[count].ly = -32767, states[count].lt = 32767;
    states[count++].seq = 0x1234567;
    states[count].rx = -32767, states[count].ry = 32767, states[count].rt = 32767;
    states[count++].us = 123456789;
    states[count].lx = 12345, states[count].ry = -321, states[count].lt = 16384;
    states[count].gyro[0] = 90000, states[count].gyro[1] = -90000, states[count].gyro[2] = 1;
    states[count].accel[0] = -1000, states[count].accel[2] = 500;
    states[count].touch[0] = (struct contact){true, 1, 65535, 65535};
    states[count++].touch[1] = (struct contact){true, 127, 0, 32768};
    states[count++].touch[1] = (struct contact){false, 5, 1000, 2000};
    assert(count <= 64);
    for (unsigned d = 0; d < device_count; d++)
        for (unsigned l = 0; l < 3; l++)
            for (unsigned s = 0; layouts_of(&devices[d], l) && s < count; s++)
                check_pack(layouts_of(&devices[d], l), &states[s]);
}

// Bytes that the CTS files show for a pad at rest and with one button
// held (READ, not copied by a program: see the lists in devices/*.h).
static void test_known_bytes(void) {
    struct pad_state rest = {0}, south = {.buttons = 1u << B_SOUTH};
    uint8_t report[REPORT_MAX];
    static const uint8_t ds4_long[10] = {0x11, 0xc0, 0x00, 0x80, 0x80, 0x80, 0x80, 0x08, 0, 0};
    static const uint8_t sony_short[10] = {0x01, 0x80, 0x80, 0x80, 0x80, 0x08, 0, 0, 0, 0};
    static const uint8_t xbox[17] = {0x01, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x80};

    pack_report(find_device("ds4-bt")->full, &rest, report);
    assert(!memcmp(report, ds4_long, 10) && report[35] == 1 && report[37] == 0x80);
    pack_report(find_device("ds4-bt")->full, &south, report);
    assert(report[7] == 0x28);
    pack_report(find_device("ds4-bt")->basic, &rest, report);
    assert(!memcmp(report, sony_short, 10));
    pack_report(find_device("ds4-usb")->basic, &south, report);
    assert(report[5] == 0x28 && report[30] == 0x18 && report[33] == 1 && report[35] == 0x80);
    pack_report(find_device("dualsense-bt")->basic, &south, report);
    assert(report[5] == 0x28);
    pack_report(find_device("dualsense-usb")->basic, &south, report);
    assert(report[1] == 0x80 && report[8] == 0x28 && report[33] == 0x80 && report[37] == 0x80);
    pack_report(find_device("dualsense-bt")->full, &south, report);
    assert(report[0] == 0x31 && report[1] == 0 && report[9] == 0x28);
    pack_report(find_device("xbox-bt")->basic, &rest, report);
    assert(!memcmp(report, xbox, 17));
    pack_report(find_device("xbox-bt")->basic, &south, report);
    assert(report[14] == 0x01);
    pack_report(find_device("xboxone-bt")->system, &(struct pad_state){.buttons = 1u << B_SYS},
                report);
    assert(report[0] == 0x02 && report[1] == 0x01);
}

static int16_t le16(const uint8_t *at) {
    return (int16_t)(at[0] | at[1] << 8);
}

// The calibration answers, read the way the drivers read them. A zero
// denominator here would be a division by zero in the kernel.
static void test_features(void) {
    for (unsigned d = 0; d < device_count; d++) {
        const struct device *device = &devices[d];
        for (unsigned f = 0; f < device->feature_count; f++) {
            const struct feature *feature = &device->features[f];
            uint8_t data[80], address[6];
            assert(feature->size <= sizeof data && feature->data_size <= feature->size);
            assert(feature->data[0] == feature->id);
            assert(pack_feature(feature, 2, data) == feature->size);
            if (feature->crc_seed)
                assert(get_bits(data, feature->size - 4u, 0, 32) ==
                       crc32_seeded(0xa3, data, feature->size - 4u));
            if (feature->address_at) {
                slot_address(2, address);
                for (int i = 0; i < 6; i++) assert(data[feature->address_at + i] == address[5 - i]);
                assert(address[0] == 0x02 && address[5] == 2);
            }
            if (feature->id != 0x02 && feature->id != 0x05) continue;
            int plus[3], minus[3];
            // Only the Bluetooth calibration report of a DualShock 4 groups
            // the references; its 0x02 has the USB order on both transports.
            bool sony_bt_order = feature->id == 0x05 && device->full && device->full->id == 0x11;
            for (int axis = 0; axis < 3; axis++) {
                assert(le16(data + 1 + 2 * axis) == 0);
                plus[axis] = le16(data + (sony_bt_order ? 7 + 2 * axis : 7 + 4 * axis));
                minus[axis] = le16(data + (sony_bt_order ? 13 + 2 * axis : 9 + 4 * axis));
                // 1080 * 1024 * raw / 17280 = 64 * raw: 16 raw per degree
                // per second becomes the kernel's 1024.
                assert(plus[axis] - minus[axis] == 17280);
                assert(le16(data + 23 + 4 * axis) - le16(data + 25 + 4 * axis) == 16384);
                assert(le16(data + 23 + 4 * axis) + le16(data + 25 + 4 * axis) == 0);
            }
            assert(le16(data + 19) + le16(data + 21) == 1080);
        }
    }
    // A Bluetooth DualShock 4 answers both calibration reports, and either
    // request starts the long report.
    const struct device *bt = find_device("ds4-bt");
    assert(bt->features[0].id == 0x02 && bt->features[0].size == 37 && !bt->features[0].crc_seed);
    assert(bt->features[1].id == 0x05 && bt->features[1].size == 41);
    assert(bt->wake[0] == 0x02 && bt->wake[1] == 0x05);
    assert(find_device("ds4-usb")->features[0].size == 37);
}

static void at(enum timeline timeline, const char *device, unsigned options, uint64_t ms,
               struct moment *moment) {
    timeline_at(timeline, find_device(device), options, ms * MS, moment);
}

static void test_full(void) {
    struct moment m, again;
    at(TL_FULL, "ds4-bt", 0, 0, &m);
    assert(m.phase == PH_IDLE && !m.state.buttons && m.state.accel[1] == 1000);
    at(TL_FULL, "ds4-bt", 0, 1050, &m);
    assert(m.phase == PH_GESTURE && m.state.buttons == 1u << B_SOUTH);
    at(TL_FULL, "ds4-bt", 0, 1100, &m);
    assert(m.phase == PH_GESTURE && !m.state.buttons);

    // The left stick starts up and goes clockwise: right is a quarter in.
    at(TL_FULL, "ds4-bt", 0, 1200, &m);
    assert(m.phase == PH_STICK_L && m.state.lx == 0 && m.state.ly == -32767);
    at(TL_FULL, "ds4-bt", 0, 1575, &m);
    assert(m.state.lx == 32767 && m.state.ly == 0 && !m.state.rx && !m.state.ry);
    at(TL_FULL, "ds4-bt", 0, 3075, &m);
    assert(m.phase == PH_STICK_R && m.state.rx == 32767 && m.state.ry == 0 && !m.state.lx);
    unsigned distinct = 0;
    int last_x = 1, last_y = 1;
    for (uint64_t ms = 1200; ms < 2700; ms += 4) {
        at(TL_FULL, "ds4-bt", 0, ms, &m);
        if (m.state.lx != last_x || m.state.ly != last_y) distinct++;
        last_x = m.state.lx, last_y = m.state.ly;
        long radius = lround(hypot(m.state.lx, m.state.ly));
        assert(radius > 32700 && radius < 32800);
    }
    assert(distinct == 64);

    static const uint8_t dpad[8] = {1, 3, 2, 6, 4, 12, 8, 9};
    for (unsigned i = 0; i < 8; i++) {
        at(TL_FULL, "ds4-bt", 0, 4200 + 200 * i + 100, &m);
        assert(m.phase == PH_DPAD && m.state.dpad == dpad[i]);
    }

    at(TL_FULL, "ds4-bt", 0, 6300, &m);
    assert(m.phase == PH_TRIGGER_L && m.state.lt == 32767 && !m.state.rt);
    assert(m.state.buttons == 1u << B_L2);
    at(TL_FULL, "ds4-bt", 0, 7300, &m);
    assert(m.phase == PH_TRIGGER_R && m.state.rt == 32767 && m.state.buttons == 1u << B_R2);
    at(TL_FULL, "ds4-bt", 0, 5800, &m);
    assert(!m.state.lt && !m.state.buttons);
    // The Xbox pads have no digital trigger, the Steam one closes late.
    at(TL_FULL, "xbox-bt", 0, 6300, &m);
    assert(m.state.lt == 32767 && !m.state.buttons);
    at(TL_FULL, "steam-usb", 0, 6000, &m);
    assert(m.state.lt > 0 && !m.state.buttons);
    at(TL_FULL, "steam-usb", 0, 6300, &m);
    assert(m.state.buttons == 1u << B_L2);

    at(TL_FULL, "ds4-bt", 0, 11000, &m);
    assert(m.phase == PH_TOUCH1 && m.state.touch[0].down && !m.state.touch[1].down);
    assert(m.state.touch[0].x == 6553 && m.state.touch[0].y == 32767);
    at(TL_FULL, "ds4-bt", 0, 11480, &m);
    assert(m.state.touch[0].x == 58981 && m.state.touch[0].y == 32767);
    at(TL_FULL, "ds4-bt", 0, 11959, &m);
    assert(m.state.touch[0].down && m.state.touch[0].x == 58981 && m.state.touch[0].y < 6700);
    at(TL_FULL, "ds4-bt", 0, 11960, &m);
    assert(!m.state.touch[0].down);
    at(TL_FULL, "ds4-bt", 0, 12480, &m);
    assert(m.phase == PH_TOUCH2 && m.state.touch[0].down && m.state.touch[1].down);
    assert(m.state.touch[0].x == 16383 && m.state.touch[1].x == 49151);
    assert(m.state.touch[0].id != m.state.touch[1].id);
    at(TL_FULL, "ds4-bt", 0, 12999, &m);
    assert(!m.state.touch[0].down && !m.state.touch[1].down);

    // Yaw, pitch, roll: peak rate a quarter into each second.
    static const uint8_t axis[3] = {1, 0, 2};
    for (unsigned i = 0; i < 3; i++) {
        at(TL_FULL, "ds4-bt", 0, 13250 + 1000 * i, &m);
        assert(m.phase == (enum phase)(PH_YAW + i));
        for (unsigned a = 0; a < 3; a++) assert(m.state.gyro[a] == (a == axis[i] ? 90000 : 0));
        at(TL_FULL, "ds4-bt", 0, 13750 + 1000 * i, &m);
        assert(m.state.gyro[axis[i]] == -90000);
    }
    // Half way through the pitch the pad leans 28.6 degrees, and gravity
    // keeps its length throughout.
    at(TL_FULL, "ds4-bt", 0, 14500, &m);
    assert(abs(m.state.accel[1] - 878) < 3 && abs(m.state.accel[2] - 479) < 3);
    for (uint64_t ms = 13000; ms < 16000; ms += 4) {
        at(TL_FULL, "ds4-bt", 0, ms, &m);
        double length = sqrt((double)m.state.accel[0] * m.state.accel[0] +
                             (double)m.state.accel[1] * m.state.accel[1] +
                             (double)m.state.accel[2] * m.state.accel[2]);
        assert(fabs(length - 1000) < 3);
    }

    at(TL_FULL, "ds4-bt", 0, 16999, &m);
    assert(m.phase == PH_IDLE);
    at(TL_FULL, "ds4-bt", 0, 17000, &m);
    assert(m.phase == PH_OFF);
    at(TL_FULL, "ds4-bt", 0, 18999, &m);
    assert(m.phase == PH_OFF);
    at(TL_FULL, "ds4-bt", 0, 19000, &m);
    assert(m.phase == PH_IDLE);
    at(TL_FULL, "ds4-bt", 0, 19250, &m);
    assert(m.phase == PH_GESTURE && m.state.buttons == 1u << B_SOUTH);
    at(TL_FULL, "ds4-bt", 0, 60000, &m);
    assert(m.phase == PH_IDLE && !m.state.buttons && m.state.us == 60000 * MS);

    // The same input gives the same bytes.
    at(TL_FULL, "ds4-bt", 0, 14321, &m);
    at(TL_FULL, "ds4-bt", 0, 14321, &again);
    assert(!memcmp(&m, &again, sizeof m));
}

// Each button of the buttons phase is down for 150 ms of its 200, alone,
// and the two hazardous ones appear only on request.
static void test_buttons(void) {
    static const struct {
        const char *device;
        unsigned options, count;
        uint8_t last;
    } cases[] = {
        {"ds4-bt", 0, 9, B_START},
        {"ds4-bt", OPT_SYS | OPT_CLICK, 11, B_PAD},
        {"dualsense-bt", 0, 10, B_MUTE},
        {"edge-bt", 0, 14, B_PADDLE_R},
        {"xbox-bt", 0, 10, B_SHARE},
        {"xbox-bt", OPT_CLICK, 10, B_SHARE},
        {"xboxone-bt", OPT_SYS, 10, B_SYS},
        {"xbox-usb", 0, 10, B_SHARE},
        {"steam-usb", 0, 14, B_QAM},
        {"steam-usb", OPT_SYS | OPT_CLICK, 16, B_PAD},
    };
    for (unsigned c = 0; c < sizeof cases / sizeof *cases; c++) {
        const struct device *device = find_device(cases[c].device);
        uint8_t order[16];
        struct moment m;
        unsigned count = button_order(device, cases[c].options, order);
        assert(count == cases[c].count && order[count - 1] == cases[c].last && count <= 16);
        uint32_t seen = 0;
        for (uint64_t ms = 0; ms < 20000; ms++) {
            timeline_at(TL_FULL, device, cases[c].options, ms * MS, &m);
            uint32_t buttons = m.state.buttons & ~(1u << B_L2 | 1u << B_R2);
            if (m.phase != PH_BUTTONS) {
                assert(m.press < 0);
                assert(!(buttons & ~(1u << B_SOUTH)));
                continue;
            }
            unsigned slot = (unsigned)(ms - 7800) / 200, into = (unsigned)(ms - 7800) % 200;
            if (slot < count && into < 150) {
                uint32_t want = 1u << order[slot];
                if (order[slot] == B_PAD) want |= 1u << B_PAD2;
                assert(m.press == order[slot] && buttons == want);
                seen |= buttons;
            } else {
                assert(m.press < 0 && !buttons);
            }
        }
        if (!(cases[c].options & OPT_SYS)) assert(!(seen & 1u << B_SYS));
        if (!(cases[c].options & OPT_CLICK)) assert(!(seen & (1u << B_PAD | 1u << B_PAD2)));
        assert(!(seen & 1u << B_SOUTH));
    }
}

static void test_other_timelines(void) {
    struct moment m;
    // axes: nothing Android would turn into a key or an arrow, on a pad
    // with digital trigger bits and on the clone with trigger switches.
    bool stick = false, left = false, right = false;
    for (uint64_t ms = 0; ms < 6000; ms++) {
        at(TL_AXES, "steam-usb", OPT_SYS | OPT_CLICK, ms, &m);
        assert(!m.state.buttons);
        at(TL_AXES, "ds4-bt", OPT_SYS | OPT_CLICK, ms, &m);
        assert((m.phase == PH_OFF) == (ms >= 5000));
        assert(!m.state.buttons);
        assert(!m.state.lx && !m.state.ly && !m.state.dpad);
        assert(!m.state.touch[0].down && !m.state.touch[1].down);
        assert(m.state.gyro[0] == 0 && m.state.accel[1] == 1000);
        stick |= m.state.rx == 32767;
        left |= m.state.lt == 32767;
        right |= m.state.rt == 32767;
        if (ms < 1000 || (ms >= 4500 && ms < 5000))
            assert(m.phase == PH_IDLE && !m.state.rx && !m.state.lt && !m.state.rt);
    }
    assert(stick && left && right);

    for (uint64_t ms = 0; ms < 30000; ms += 10) {
        at(TL_HOLD, "xbox-bt", 0, ms, &m);
        assert(m.phase != PH_OFF);
        assert((m.state.buttons == 1u << B_SOUTH) == (ms >= 1000 && ms < 1100));
        at(TL_REPLUG, "xbox-bt", 0, ms, &m);
        assert((m.phase == PH_OFF) == (ms % 4000 >= 2000));
        assert((m.state.buttons == 1u << B_SOUTH) == (ms % 4000 >= 1000 && ms % 4000 < 1100));
    }

    // loop: the first pass is `full`, later passes start at the sticks.
    struct moment full;
    for (uint64_t ms = 0; ms < 20000; ms += 50) {
        at(TL_FULL, "edge-bt", 0, ms, &full);
        at(TL_LOOP, "edge-bt", 0, ms, &m);
        assert(!memcmp(&m, &full, sizeof m));
        at(TL_FULL, "edge-bt", 0, ms < 18800 ? ms + 1200 : ms, &full);
        at(TL_LOOP, "edge-bt", 0, ms < 18800 ? ms + 20000 + 18800 : ms, &m);
        m.state.us = full.state.us;
        assert(!memcmp(&m, &full, sizeof m));
    }
}

static void test_mode(void) {
    struct pad_mode mode;
    assert(!parse_mode("off\n", 4, &mode) && mode.count == 0);
    assert(!parse_mode("ds4-bt", 6, &mode) && mode.count == 1);
    assert(mode.pads[0].device == find_device("ds4-bt") && mode.pads[0].timeline == TL_FULL);
    assert(mode.pads[0].hz == 250 && !mode.pads[0].options);
    const char *line = "dualsense-bt:axes xbox-bt:loop:sys,click,hz=60 steam-usb::realname ds4-usb:hold\n";
    assert(!parse_mode(line, strlen(line), &mode) && mode.count == 4);
    assert(mode.pads[0].timeline == TL_AXES && mode.pads[1].timeline == TL_LOOP);
    assert(mode.pads[1].options == (OPT_SYS | OPT_CLICK) && mode.pads[1].hz == 60);
    assert(mode.pads[2].options == OPT_REALNAME && mode.pads[2].timeline == TL_FULL);
    assert(mode.pads[3].device == find_device("ds4-usb") && mode.pads[3].timeline == TL_HOLD);

    static const struct {
        const char *line, *reason;
    } bad[] = {
        {"", "empty"}, {"\n", "empty"}, {" ", "empty"}, {"DS4-BT", "character"},
        {"ds4-bt\nxbox-bt\n", "character"}, {"ds4-bt;", "character"}, {"ds5", "device"},
        {"off ds4-bt", "device"}, {"ds4-bt:fast", "timeline"}, {"ds4-bt:full:loud", "option"},
        {"ds4-bt:full:hz=0", "hz"}, {"ds4-bt:full:hz=1001", "hz"}, {"ds4-bt:full:hz=", "hz"},
        {"ds4-bt:full:hz=2.5", "hz"}, {"ds4-bt:full:sys:click", "option"},
        {"ds4-bt ds4-bt ds4-bt ds4-bt ds4-bt", "too-many"},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        const char *reason = parse_mode(bad[i].line, strlen(bad[i].line), &mode);
        assert(reason && !strcmp(reason, bad[i].reason) && mode.count == 0);
    }
    char longest[200];
    memset(longest, ' ', sizeof longest);
    memcpy(longest, "ds4-bt", 6);
    assert(!parse_mode(longest, 127, &mode) && mode.count == 1);
    assert(!strcmp(parse_mode(longest, 128, &mode), "too-long"));
    longest[127] = '\n';
    assert(!parse_mode(longest, 128, &mode));
    assert(!strcmp(parse_mode("ds4-bt\0x", 8, &mode), "character"));
}

// The clones: codes the 4.4 kernel accepts, none twice, every axis value
// inside the range it declares.
static void test_clones(void) {
    for (unsigned d = 0; d < device_count; d++) {
        const struct device *device = &devices[d];
        if (device->route == ROUTE_UHID) {
            const struct rdesc *rdesc = find_rdesc(device->descriptor);
            assert(rdesc && rdesc->size && rdesc->size <= 4096);
            assert(rdesc->vendor == device->vendor && rdesc->product == device->product_id);
            assert(device->basic && !device->node_count);
            continue;
        }
        assert(device->node_count >= 1 && device->node_count <= 2 && !device->basic);
        for (unsigned n = 0; n < device->node_count; n++) {
            const struct evnode *node = &device->nodes[n];
            for (unsigned k = 0; k < node->key_count; k++) {
                assert(node->keys[k].code <= 0x2ff && node->key_count <= 32);
                for (unsigned other = 0; other < k; other++)
                    assert(node->keys[k].code != node->keys[other].code &&
                           node->keys[k].button != node->keys[other].button);
            }
            for (unsigned a = 0; a < node->abs_count; a++) {
                assert(node->abs[a].code < 0x40 && node->abs_count <= 16);
                for (unsigned other = 0; other < a; other++)
                    assert(node->abs[a].code != node->abs[other].code);
                for (uint64_t ms = 0; ms < 17000; ms += 4) {
                    struct moment m;
                    timeline_at(TL_FULL, device, 0, ms * MS, &m);
                    int32_t value = ev_value(device, &node->abs[a], &m.state);
                    assert(value >= node->abs[a].min && value <= node->abs[a].max);
                }
            }
        }
    }
    // Extremes of the clone's scaling.
    const struct device *xbox = find_device("xbox-usb"), *steam = find_device("steam-usb");
    struct pad_state s = {.lx = -32767, .ly = 32767, .lt = 32767, .dpad = DPAD_UP | DPAD_LEFT};
    assert(ev_value(xbox, &xbox->nodes[0].abs[0], &s) == -32768);
    assert(ev_value(xbox, &xbox->nodes[0].abs[1], &s) == 32767);
    assert(ev_value(xbox, &xbox->nodes[0].abs[4], &s) == -1);
    assert(ev_value(xbox, &xbox->nodes[0].abs[5], &s) == -1);
    assert(ev_value(xbox, &xbox->nodes[0].abs[6], &s) == 1023);
    s.touch[0] = (struct contact){true, 1, 65535, 0};
    s.accel[1] = 1000, s.gyro[2] = -90000;
    assert(ev_value(steam, &steam->nodes[0].abs[4], &s) == 32766);
    assert(ev_value(steam, &steam->nodes[0].abs[5], &s) == 32767);
    assert(ev_value(steam, &steam->nodes[0].abs[6], &s) == 0);
    assert(ev_value(steam, &steam->nodes[1].abs[1], &s) == 16384);
    assert(ev_value(steam, &steam->nodes[1].abs[5], &s) == -1440);
}

int main(void) {
    test_crc();
    test_bits();
    test_sine();
    test_layout_shape();
    test_packing();
    test_known_bytes();
    test_features();
    test_full();
    test_buttons();
    test_other_timelines();
    test_mode();
    test_clones();
    puts("padsim unit tests passed.");
    return 0;
}
