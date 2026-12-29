// The scripted timelines. Every value is a function of the timeline time
// alone, in integer arithmetic over one fixed table, so two runs and two
// machines produce the same reports.
#include "padsim.h"

#include <string.h>

const char *const timeline_names[TL_COUNT] = {"full", "axes", "hold", "replug", "loop"};
const char *const phase_names[PH_COUNT] = {
    "off", "idle", "gesture", "stick-left", "stick-right", "dpad", "trigger-left",
    "trigger-right", "buttons", "touch1", "touch2", "yaw", "pitch", "roll",
};

#define MS 1000ull

// A quarter sine wave, 256 steps to the turn, scaled to 32767.
static const int16_t quarter[65] = {
    0,     804,   1608,  2410,  3212,  4011,  4808,  5602,
    6393,  7179,  7962,  8739,  9512,  10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767,
};

// Sine of an angle given in 1/65536 of a turn.
int16_t sine(uint32_t turn16) {
    turn16 &= 0xffff;
    uint32_t in_half = turn16 & 0x7fff;
    uint32_t in_quarter = in_half > 0x4000 ? 0x8000 - in_half : in_half;
    uint32_t index = in_quarter >> 8, part = in_quarter & 0xff;
    int32_t value = quarter[index];
    if (part) value += (quarter[index + 1] - quarter[index]) * (int32_t)part / 256;
    return (int16_t)(turn16 & 0x8000 ? -value : value);
}

static int16_t cosine(uint32_t turn16) {
    return sine(turn16 + 0x4000);
}

// Which buttons the buttons phase presses, in order. The south button is
// not here: the gesture presses it. A button the device does not have is
// not listed; one that only its long report has is listed and the caller
// notes when the report in use cannot carry it.
static bool has_button(const struct device *device, unsigned button) {
    const struct layout *layouts[3] = {device->basic, device->full, device->system};
    for (int l = 0; l < 3; l++)
        if (layouts[l] && find_field(layouts[l], C_BTN + button)) return true;
    for (unsigned n = 0; n < device->node_count; n++)
        for (unsigned k = 0; k < device->nodes[n].key_count; k++)
            if (device->nodes[n].keys[k].button == button) return true;
    return false;
}

unsigned button_order(const struct device *device, unsigned options, uint8_t order[16]) {
    static const uint8_t common[] = {
        B_EAST, B_WEST, B_NORTH, B_L1, B_R1, B_L3, B_R3, B_SELECT, B_START,
    };
    static const uint8_t extras[] = {
        B_SHARE, B_MUTE, B_FN1, B_FN2, B_PADDLE_L, B_PADDLE_R,
        B_GRIP_L, B_GRIP_R, B_GRIP_L2, B_GRIP_R2, B_QAM,
    };
    unsigned count = sizeof common;
    memcpy(order, common, sizeof common);
    for (unsigned i = 0; i < sizeof extras; i++)
        if (has_button(device, extras[i])) order[count++] = extras[i];
    // Off by default: the system button leaves the browser, and the pad
    // click of a DualShock 4 is a mouse click to Android.
    if (options & OPT_SYS && has_button(device, B_SYS)) order[count++] = B_SYS;
    if (options & OPT_CLICK && has_button(device, B_PAD)) order[count++] = B_PAD;
    return count;
}

static void circle(uint64_t elapsed, int16_t *x, int16_t *y) {
    // 64 steps in 1500 ms, clockwise from up.
    uint32_t step = (uint32_t)(elapsed * 64 / (1500 * MS));
    *x = sine(step * 1024);
    *y = (int16_t)-cosine(step * 1024);
}

static uint16_t ramp(uint64_t elapsed) {
    // 0 to full and back in 1000 ms.
    uint64_t half = 500 * MS;
    uint64_t rising = elapsed < half ? elapsed : 2 * half - elapsed;
    return (uint16_t)(rising * 32767 / half);
}

static uint16_t between(uint32_t from, uint32_t to, uint64_t elapsed, uint64_t span) {
    // Fractions of the surface in 1/1000.
    int64_t at = (int64_t)from + ((int64_t)to - (int64_t)from) * (int64_t)elapsed / (int64_t)span;
    return (uint16_t)(at * 65535 / 1000);
}

// A contact stays down for the first 960 ms of a touch phase and is up
// for the last 40, so that the kernel sees the finger lift before the
// next phase puts one down elsewhere.
#define TOUCH_SPAN (960 * MS)

static void touch_one(uint64_t elapsed, struct pad_state *s) {
    struct contact *c = &s->touch[0];
    uint64_t t = elapsed < TOUCH_SPAN ? elapsed : TOUCH_SPAN;
    c->id = 1;
    c->down = elapsed < TOUCH_SPAN;
    if (t < TOUCH_SPAN / 2) {
        c->x = between(100, 900, t, TOUCH_SPAN / 2);
        c->y = between(500, 500, 0, 1);
    } else {
        c->x = between(900, 900, 0, 1);
        c->y = between(500, 100, t - TOUCH_SPAN / 2, TOUCH_SPAN / 2);
    }
}

static void touch_two(uint64_t elapsed, struct pad_state *s) {
    uint64_t t = elapsed < TOUCH_SPAN ? elapsed : TOUCH_SPAN;
    uint64_t out = t < TOUCH_SPAN / 2 ? t : TOUCH_SPAN - t;
    for (int i = 0; i < 2; i++) {
        struct contact *c = &s->touch[i];
        c->id = (uint8_t)(2 + i);
        c->down = elapsed < TOUCH_SPAN;
        c->x = between(500, i ? 750 : 250, out, TOUCH_SPAN / 2);
        c->y = between(500, 500, 0, 1);
    }
}

// Where the contacts were left by the phases that have passed, so that a
// lifted contact keeps reporting its last position, as a pad does.
static void touch_after(int phases, struct pad_state *s) {
    if (phases >= 1) touch_one(1000 * MS, s);
    if (phases >= 2) touch_two(1000 * MS, s);
}

static void motion(int axis, uint64_t elapsed, struct pad_state *s) {
    // One sine period of angular rate, peak 90 degrees per second. The
    // angle is its integral, 90 / (2 pi) * (1 - cos) degrees, at most 28.6.
    uint32_t turn = (uint32_t)(elapsed * 65536 / (1000 * MS));
    s->gyro[axis] = (int32_t)(90000ll * sine(turn) / 32767);
    // 2608 = 28.648 degrees / 2, in 1/65536 of a turn.
    uint32_t angle = (uint32_t)(2608 * (32767 - cosine(turn)) / 32767);
    int32_t along = 1000 * cosine(angle) / 32767, across = 1000 * sine(angle) / 32767;
    // Yaw turns about the vertical and leaves gravity where it is.
    if (axis == 0) s->accel[1] = along, s->accel[2] = across;
    if (axis == 2) s->accel[1] = along, s->accel[0] = -across;
}

static void rest(struct pad_state *s, uint64_t us) {
    memset(s, 0, sizeof *s);
    s->accel[1] = 1000;
    s->us = us;
}

static bool within(uint64_t t, uint64_t from_ms, uint64_t to_ms) {
    return t >= from_ms * MS && t < to_ms * MS;
}

static void gesture(uint64_t elapsed, struct moment *out) {
    out->phase = PH_GESTURE;
    if (elapsed < 100 * MS) out->state.buttons |= 1u << B_SOUTH;
}

static void full_at(const struct device *device, unsigned options, uint64_t t, struct moment *out) {
    struct pad_state *s = &out->state;
    if (within(t, 17000, 19000)) {
        out->phase = PH_OFF;
        return;
    }
    out->phase = PH_IDLE;
    // The reconnected pad at 19000 starts with a clean touch surface.
    touch_after(t >= 17000 * MS ? 0 : t >= 13000 * MS ? 2 : t >= 12000 * MS ? 1 : 0, s);
    if (within(t, 1000, 1200)) gesture(t - 1000 * MS, out);
    else if (within(t, 19200, 19400)) gesture(t - 19200 * MS, out);
    else if (within(t, 1200, 2700)) {
        out->phase = PH_STICK_L;
        circle(t - 1200 * MS, &s->lx, &s->ly);
    } else if (within(t, 2700, 4200)) {
        out->phase = PH_STICK_R;
        circle(t - 2700 * MS, &s->rx, &s->ry);
    } else if (within(t, 4200, 5800)) {
        // Eight positions, 200 ms each, clockwise from up.
        static const uint8_t positions[8] = {
            DPAD_UP, DPAD_UP | DPAD_RIGHT, DPAD_RIGHT, DPAD_RIGHT | DPAD_DOWN,
            DPAD_DOWN, DPAD_DOWN | DPAD_LEFT, DPAD_LEFT, DPAD_LEFT | DPAD_UP,
        };
        out->phase = PH_DPAD;
        s->dpad = positions[(t - 4200 * MS) / (200 * MS)];
    } else if (within(t, 5800, 6800)) {
        out->phase = PH_TRIGGER_L;
        s->lt = ramp(t - 5800 * MS);
    } else if (within(t, 6800, 7800)) {
        out->phase = PH_TRIGGER_R;
        s->rt = ramp(t - 6800 * MS);
    } else if (within(t, 7800, 11000)) {
        // 150 ms down, 50 ms up, one button per 200 ms.
        uint8_t order[16];
        unsigned count = button_order(device, options, order);
        unsigned index = (unsigned)((t - 7800 * MS) / (200 * MS));
        out->phase = PH_BUTTONS;
        if (index < count && (t - 7800 * MS) % (200 * MS) < 150 * MS) {
            out->press = order[index];
            s->buttons |= 1u << order[index];
            // The Steam Controller has two pads that click.
            if (order[index] == B_PAD) s->buttons |= 1u << B_PAD2;
        }
    } else if (within(t, 11000, 12000)) {
        out->phase = PH_TOUCH1;
        touch_one(t - 11000 * MS, s);
    } else if (within(t, 12000, 13000)) {
        out->phase = PH_TOUCH2;
        touch_two(t - 12000 * MS, s);
    } else if (within(t, 13000, 16000)) {
        // Yaw, pitch, roll: gyro axes 1, 0, 2.
        static const uint8_t axes[3] = {1, 0, 2};
        unsigned index = (unsigned)((t - 13000 * MS) / (1000 * MS));
        uint64_t elapsed = (t - 13000 * MS) % (1000 * MS);
        out->phase = (enum phase)(PH_YAW + index);
        motion(axes[index], elapsed, s);
    }
}

// The session-safe timeline: right stick and triggers only. No button, no
// left stick and no hat, because Android turns those into keys and arrow
// presses when no page consumes the pad. That includes the digital bits
// of the triggers, which a real pad would set here: they are keys too.
static void axes_at(uint64_t t, struct moment *out) {
    struct pad_state *s = &out->state;
    out->phase = t >= 5000 * MS ? PH_OFF : PH_IDLE;
    if (within(t, 1000, 2500)) {
        out->phase = PH_STICK_R;
        circle(t - 1000 * MS, &s->rx, &s->ry);
    } else if (within(t, 2500, 3500)) {
        out->phase = PH_TRIGGER_L;
        s->lt = ramp(t - 2500 * MS);
    } else if (within(t, 3500, 4500)) {
        out->phase = PH_TRIGGER_R;
        s->rt = ramp(t - 3500 * MS);
    }
}

uint64_t timeline_length(enum timeline timeline) {
    static const uint32_t ms[TL_COUNT] = {20000, 6000, 2000, 8000, 38800};
    return ms[timeline] * MS;
}

void timeline_at(enum timeline timeline, const struct device *device, unsigned options,
                 uint64_t us, struct moment *out) {
    memset(out, 0, sizeof *out);
    out->press = -1;
    rest(&out->state, us);
    switch (timeline) {
    case TL_LOOP:
        // One pass, then again from the first stick circle. Each pass
        // disconnects and reconnects.
        if (us >= 20000 * MS) us = 1200 * MS + (us - 20000 * MS) % (18800 * MS);
        // fallthrough
    case TL_FULL:
        if (us < 20000 * MS) full_at(device, options, us, out);
        else out->phase = PH_IDLE;
        break;
    case TL_AXES:
        axes_at(us, out);
        break;
    case TL_REPLUG:
        // Two seconds connected, two seconds gone. The press is what makes
        // a browser show the pad to a page.
        us %= 4000 * MS;
        if (us >= 2000 * MS) {
            out->phase = PH_OFF;
            break;
        }
        // fallthrough
    case TL_HOLD:
        out->phase = PH_IDLE;
        if (within(us, 1000, 1200)) gesture(us - 1000 * MS, out);
        break;
    default:
        break;
    }
    // The digital trigger bits follow the analog values as on the device.
    if (device->trigger_click && timeline != TL_AXES) {
        if (out->state.lt >= device->trigger_click) out->state.buttons |= 1u << B_L2;
        if (out->state.rt >= device->trigger_click) out->state.buttons |= 1u << B_R2;
    }
}
