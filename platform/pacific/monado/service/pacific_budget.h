// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Limit a single stall's contribution to Monado's existing 0.2 filter.
// Keep the measured timestamps, fence waits and scheduling decisions intact.
static inline int64_t
pacific_stage(int64_t previous, int64_t sample, int64_t period)
{
	if (sample < 0 || period <= 0) {
		return previous;
	}
	int64_t limit = previous + 2 * period;
	return sample < limit ? sample : limit;
}

// Leave a slot for rounding to the display timeline and half a slot
// for sensor age and transport inside the four-period prediction guard.
// This limits lookahead, not cadence. A slow image still waits for its fence.
static inline int64_t
pacific_budget(int64_t work, int64_t period)
{
	const int64_t cap = 2 * period + period / 2;
	return period > 0 && work > cap ? cap : work;
}
