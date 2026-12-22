// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Both fences have completed. Give a strictly newer submission's
// predecessor one display interval to be acquired, starting at contention.
// Never add delay to an empty slot or a non-increasing display timestamp.
static inline int64_t
pacific_handoff_delay(int64_t now, int64_t scheduled, int64_t progress, int64_t *start)
{
	if (scheduled <= 0 || scheduled >= now || progress <= scheduled) {
		return 0;
	}
	if (*start == 0) {
		*start = now;
	}
	const int64_t remaining = 13903800 - (now - *start);
	if (remaining <= 0) {
		return 0;
	}
	return remaining < 1000000 ? remaining : 1000000;
}
