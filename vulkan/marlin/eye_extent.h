#pragma once
#include <stdint.h>

// API 25 RGBA8 eye images only. Validate the real gralloc geometry separately.
static inline int go_eye_extent(uint32_t w, uint32_t h) {
    return w >= 320 && w <= 2560 && h >= 320 && h <= 2560 && !((w | h) & 15);
}
static inline int go_eye_stride(uint32_t w, uint32_t stride) {
    return stride >= w && stride <= w + 512 && !(stride & 31);
}
