// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
namespace warp {
// serial is the number of completed CPU submissions just after the read.
// A successful submission into the same ring slot waits for its previous
// fence before reusing it. Use a 64-bit submission counter.
constexpr bool retired(uint64_t cursor,uint64_t serial,uint64_t slots) {
    return uint64_t(cursor-serial)>=slots;
}
}
