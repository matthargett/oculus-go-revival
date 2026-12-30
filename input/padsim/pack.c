// Turns the device-independent state into report bytes by the tables.
#include "padsim.h"

#include <string.h>

// CRC-32 as zlib computes it, over one seed byte and then the data. The
// seed stands for the Bluetooth header byte that the pads include.
uint32_t crc32_seeded(uint8_t seed, const uint8_t *data, size_t size) {
    uint32_t crc = 0xffffffff;
    for (size_t i = 0; i <= size; i++) {
        crc ^= i ? data[i - 1] : seed;
        for (int bit = 0; bit < 8; bit++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return ~crc;
}

void put_bits(uint8_t *report, unsigned byte, unsigned bit, unsigned width, uint32_t value) {
    for (unsigned i = 0; i < width; i++) {
        unsigned at = byte * 8 + bit + i;
        uint8_t mask = (uint8_t)(1u << (at & 7));
        if (value >> i & 1) report[at >> 3] |= mask;
        else report[at >> 3] &= (uint8_t)~mask;
    }
}

uint32_t get_bits(const uint8_t *report, unsigned byte, unsigned bit, unsigned width) {
    uint32_t value = 0;
    for (unsigned i = 0; i < width; i++) {
        unsigned at = byte * 8 + bit + i;
        value |= (uint32_t)(report[at >> 3] >> (at & 7) & 1) << i;
    }
    return value;
}

const struct field *find_field(const struct layout *layout, unsigned control) {
    for (unsigned i = 0; i < layout->count; i++)
        if (layout->fields[i].control == control) return &layout->fields[i];
    return NULL;
}

// A stick rests in the middle of an unsigned range and reaches both ends,
// so the two halves scale separately.
static uint32_t stick(int value, unsigned width) {
    int centre = 1 << (width - 1);
    return (uint32_t)(centre + (value < 0 ? value * centre / 32767 : value * (centre - 1) / 32767));
}

static uint32_t hat(uint8_t kind, uint8_t dpad) {
    // Clockwise from up. Opposite directions cancel.
    static const int8_t position[16] = {
        -1, 0, 2, 1, 4, -1, 3, 2, 6, 7, -1, 0, 5, 6, 4, -1,
    };
    int at = position[dpad & 15];
    if (kind == HAT_1_8) return (uint32_t)(at + 1);
    return at < 0 ? 8 : (uint32_t)at;
}

uint32_t field_value(const struct layout *layout, const struct field *field,
                     const struct pad_state *state) {
    unsigned control = field->control;
    if (control >= C_BTN) return state->buttons >> (control - C_BTN) & 1;
    const struct contact *touch = &state->touch[control >= C_T1_ID];
    switch (control) {
    case C_CONST: return field->value;
    case C_LX: return stick(state->lx, field->width);
    case C_LY: return stick(state->ly, field->width);
    case C_RX: return stick(state->rx, field->width);
    case C_RY: return stick(state->ry, field->width);
    case C_LT: return state->lt * ((1u << field->width) - 1) / 32767;
    case C_RT: return state->rt * ((1u << field->width) - 1) / 32767;
    case C_HAT: return hat(layout->hat, state->dpad);
    case C_COUNTER: return state->seq;
    case C_STAMP: return (uint32_t)(state->us * layout->stamp_num / layout->stamp_den);
    case C_GX:
    case C_GY:
    case C_GZ: return (uint32_t)(state->gyro[control - C_GX] * layout->gyro_per_dps / 1000);
    case C_AX:
    case C_AY:
    case C_AZ: return (uint32_t)(state->accel[control - C_AX] * layout->accel_per_g / 1000);
    case C_TSTAMP: return state->seq;
    case C_T0_ID:
    case C_T1_ID: return touch->id;
    case C_T0_UP:
    case C_T1_UP: return !touch->down;
    case C_T0_X:
    case C_T1_X: return (uint32_t)touch->x * (layout->touch_w - 1u) / 65535;
    case C_T0_Y:
    case C_T1_Y: return (uint32_t)touch->y * (layout->touch_h - 1u) / 65535;
    }
    return 0;
}

void pack_report(const struct layout *layout, const struct pad_state *state, uint8_t *report) {
    memset(report, 0, layout->size);
    report[0] = layout->id;
    for (unsigned i = 0; i < layout->count; i++) {
        const struct field *field = &layout->fields[i];
        put_bits(report, field->byte, field->bit, field->width,
                 field_value(layout, field, state));
    }
    if (layout->crc_seed) {
        uint32_t crc = crc32_seeded(layout->crc_seed, report, layout->size - 4u);
        put_bits(report, layout->size - 4u, 0, 32, crc);
    }
}

// Locally administered, then "PSIM", then the slot. hid-sony parses this
// form out of the uniq string and refuses a second device with the same
// address, so each slot has its own.
void slot_address(unsigned slot, uint8_t address[6]) {
    static const uint8_t base[5] = {0x02, 0x50, 0x53, 0x49, 0x4d};
    memcpy(address, base, 5);
    address[5] = (uint8_t)slot;
}

size_t pack_feature(const struct feature *feature, unsigned slot, uint8_t *out) {
    memset(out, 0, feature->size);
    memcpy(out, feature->data, feature->data_size);
    if (feature->address_at) {
        uint8_t address[6];
        slot_address(slot, address);
        for (int i = 0; i < 6; i++) out[feature->address_at + i] = address[5 - i];
    }
    if (feature->crc_seed)
        put_bits(out, feature->size - 4u, 0, 32,
                 crc32_seeded(feature->crc_seed, out, feature->size - 4u));
    return feature->size;
}

// Value of one axis of a cloned input device.
int32_t ev_value(const struct device *device, const struct evabs *abs,
                 const struct pad_state *state) {
    int32_t v;
    const struct contact *pad = &state->touch[abs->source >= E_PAD1_X];
    switch (abs->source) {
    case E_LX: v = state->lx; break;
    case E_LY: v = state->ly; break;
    case E_RX: v = state->rx; break;
    case E_RY: v = state->ry; break;
    case E_LT: return state->lt * abs->max / 32767;
    case E_RT: return state->rt * abs->max / 32767;
    case E_HAT_X: return !!(state->dpad & DPAD_RIGHT) - !!(state->dpad & DPAD_LEFT);
    case E_HAT_Y: return !!(state->dpad & DPAD_DOWN) - !!(state->dpad & DPAD_UP);
    // An untouched pad reads 0, 0, as the driver reports it.
    case E_PAD0_X:
    case E_PAD1_X: return pad->down ? (pad->x - 32768) * abs->max / 32768 : 0;
    case E_PAD0_Y:
    case E_PAD1_Y: return pad->down ? (32768 - pad->y) * abs->max / 32768 : 0;
    case E_GX:
    case E_GY:
    case E_GZ: return state->gyro[abs->source - E_GX] * device->gyro_per_dps / 1000;
    case E_AX:
    case E_AY:
    case E_AZ: return state->accel[abs->source - E_AX] * device->accel_per_g / 1000;
    default: return 0;
    }
    return v < 0 ? v * -abs->min / 32767 : v * abs->max / 32767;
}
