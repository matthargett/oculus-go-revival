// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

struct advertisers {
    uint8_t ids[256][7];
    unsigned count, distinct;
};

// One LE Advertising Report event, including its subevent byte. Retain
// only address type and address, privately in RAM, for de-duplication.
static int advertising_event(struct advertisers *a, const uint8_t *p, size_t n)
{
    if (n < 2 || p[0] != 2 || !p[1])
        return -1;
    unsigned reports = p[1];
    p += 2;
    n -= 2;
    for (unsigned j = 0; j < reports; j++) {
        if (n < 10 || p[8] > 31 || p[8] + 10u > n)
            return -1;
        unsigned k = 0;
        for (; k < a->distinct; k++)
            if (!memcmp(a->ids[k], p + 1, 7))
                break;
        if (k == a->distinct && k < 256)
            memcpy(a->ids[a->distinct++], p + 1, 7);
        a->count++;
        n -= p[8] + 10;
        p += p[8] + 10;
    }
    return n ? -1 : 0;
}

struct target {
    uint8_t bytes[33];
    size_t size;
};

struct observation {
    unsigned visible, exact, folded, contains;
};

static unsigned fold_ascii(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c; }

// One observation per BSS. Beacon IEs and probe responses may duplicate
// the SSID. Folding and partial matches are diagnostics only.
static void inspect_ies(struct observation *o, const struct target *target, const uint8_t *p,
                        size_t n)
{
    while (n >= 2 && p[1] + 2u <= n) {
        size_t len = p[1];
        if (!p[0]) {
            if (!len || len > 32)
                return;
            const uint8_t *name = p + 2;
            for (size_t i = 0; i < len; i++)
                if (name[i])
                    o->visible = 1;
            size_t size = target->size;
            if (len == size && !memcmp(name, target->bytes, size))
                o->exact = 1;
            for (size_t i = 0; size && i + size <= len; i++) {
                size_t k = 0;
                while (k < size && fold_ascii(name[i + k]) == fold_ascii(target->bytes[k]))
                    k++;
                if (k == size) {
                    o->contains = 1;
                    if (size == len)
                        o->folded = 1;
                }
            }
            return;
        }
        n -= len + 2;
        p += len + 2;
    }
}
