// SPDX-License-Identifier: GPL-3.0-only
#include "pacific-grid.h"

// Simulate the producer in adapter.cpp. A translation-unit-local anchor
// would leave this producer on the old grid while the warp worker moved.
int64_t producerSlot(int64_t now,int64_t last) {
    return pacific_grid::next(now,last,pacific_grid::app,pacific_grid::offset);
}
