// SPDX-License-Identifier: MIT
#include <assert.h>
#include "pacific_handoff.h"

int
main(void)
{
	int64_t start = 0;
	int64_t now = 2000000000;
	// Empty, future and non-increasing slots keep upstream behavior.
	assert(!pacific_handoff_delay(now, 0, now, &start));
	assert(!pacific_handoff_delay(now, now + 1, now + 2, &start));
	assert(!pacific_handoff_delay(now, now - 1, now - 1, &start));
	assert(!pacific_handoff_delay(now, now - 1, now - 2, &start));
	assert(!start);

	const int64_t old = now - 50039000;
	const int64_t next = now - 3236000;
	int64_t elapsed = 0, step;
	while ((step = pacific_handoff_delay(now + elapsed, old, next, &start)) > 0) {
		assert(step <= 1000000);
		elapsed += step;
		assert(start == now && elapsed <= 13903800);
	}
	assert(elapsed == 13903800);
	assert(!pacific_handoff_delay(now + 20000000, old, next, &start));

	// In the compositor the loop exits as soon as pickup clears active.
	start = 0;
	assert(pacific_handoff_delay(now, old, next, &start) == 1000000);
	assert(!pacific_handoff_delay(now + 1000000, 0, next, &start));
	return 0;
}
