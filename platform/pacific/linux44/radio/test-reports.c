// SPDX-License-Identifier: GPL-2.0-only
// Host fixtures use synthetic data. No controller or wireless interface needed.
#include <assert.h>
#include <stdio.h>
#include "reports.h"

static void test_ies(void)
{
    const struct target t = {.bytes = "Lab", .size = 3};
    const uint8_t exact[] = {1, 1, 0, 0, 3, 'L', 'a', 'b', 1, 1, 0};
    const uint8_t folded[] = {0, 3, 'L', 'A', 'B'};
    const uint8_t partial[] = {0, 5, 'A', 'l', 'A', 'b', 'B'};
    const uint8_t hidden[] = {0, 3, 0, 0, 0};
    const uint8_t oversized[35] = {0, 33, 'L', 'a', 'b'};
    struct observation o = {0};
    inspect_ies(&o, &t, hidden, sizeof hidden);
    inspect_ies(&o, &t, oversized, sizeof oversized);
    for (size_t cut = 0; cut < 8; cut++)
        inspect_ies(&o, &t, exact, cut);
    assert(!o.visible && !o.exact && !o.folded && !o.contains);
    inspect_ies(&o, &t, partial, sizeof partial);
    assert(o.visible && !o.exact && !o.folded && o.contains);
    inspect_ies(&o, &t, folded, sizeof folded);
    assert(!o.exact && o.folded && o.contains);
    inspect_ies(&o, &t, exact, sizeof exact);
    inspect_ies(&o, &t, exact, sizeof exact);
    assert(o.exact == 1 && o.folded == 1 && o.contains == 1);

    struct target raw = {.bytes = {0xff, 0, 1}, .size = 3};
    uint8_t binary[] = {0, 3, 0xff, 0, 0};
    o = (struct observation){0};
    inspect_ies(&o, &raw, binary, sizeof binary);
    assert(o.visible && !o.exact && !o.folded && !o.contains);
    binary[4] = 1;
    inspect_ies(&o, &raw, binary, sizeof binary);
    assert(o.exact);

    uint8_t full[34] = {0, 32};
    raw.size = 32;
    memset(raw.bytes, 0x80, 32);
    memcpy(full + 2, raw.bytes, 32);
    o = (struct observation){0};
    inspect_ies(&o, &raw, full, sizeof full);
    assert(o.exact);
}

static void test_ble(void)
{
    uint8_t pair[] = {
        2, 2,
        0, 1, 1, 2, 3, 4, 5, 6, 0, 0xd0,
        3, 0, 1, 2, 3, 4, 5, 6, 2, 1, 2, 0xc0
    };
    struct advertisers a = {0};
    // Addresses are distinct by type. A duplicate never increases distinct.
    assert(!advertising_event(&a, pair, sizeof pair));
    assert(a.count == 2 && a.distinct == 2);
    assert(!advertising_event(&a, pair, sizeof pair));
    assert(a.count == 4 && a.distinct == 2);
    for (size_t cut = 0; cut < sizeof pair; cut++)
        assert(advertising_event(&a, pair, cut) < 0);
    pair[1] = 1;
    assert(advertising_event(&a, pair, sizeof pair) < 0);
    pair[1] = 0;
    assert(advertising_event(&a, pair, 2) < 0);
    uint8_t event[44] = {2, 1};
    event[10] = 32;
    assert(advertising_event(&a, event, sizeof event) < 0);
    event[10] = 31;
    a = (struct advertisers){0};
    for (unsigned i = 0; i < 300; i++) {
        event[4] = i & 255;
        event[5] = i >> 8;
        assert(!advertising_event(&a, event, 43));
    }
    assert(a.count == 300 && a.distinct == 256);
}

int main(void)
{
    test_ies();
    test_ble();
    puts("Passive SSID and LE report fixtures passed");
}
