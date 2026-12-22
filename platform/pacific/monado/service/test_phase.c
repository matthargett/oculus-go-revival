// SPDX-License-Identifier: MIT
#include "pacific_phase.h"
#include <assert.h>
#include <stdlib.h>

static void
drive(int64_t hardware, int64_t initial)
{
	struct pacific_clock c = {0};
	const int64_t start = 2000000000LL;
	int64_t wake = start + initial;
	for (int i = 0; i < 420; i++) {
		const int64_t now = wake + 6400000;
		const int64_t fallback = wake + 13888889;
		const int64_t sample = start + (i - 3) * hardware + (i % 2 ? 13000 : -13000);
		if (i % 13) {
			pacific_observe(&c, sample, now, 1);
			pacific_observe(&c, sample, now, 2);
			assert(c.anchor == sample);
			assert(c.source == 1);
			pacific_observe(&c, sample + 7800000, now, 1);
			assert(c.anchor == sample);
		}
		const int64_t next = pacific_schedule(&c, now, fallback);
		assert(next > wake && next >= now);
		assert(llabs(next - wake - hardware) <= 190000);
		if (i < 3) {
			assert(!c.locked && next == fallback);
		}
		if (i > 130) {
			assert(c.locked && llabs(c.period - hardware) < 8000);
			int64_t error = (next + 7750000 - start + hardware / 2) % hardware - hardware / 2;
			assert(llabs(error) <= 42000);
		}
		wake = next;
	}

	// A late compositor must not schedule a previous slot.
	int64_t late = wake + 42000000;
	assert(pacific_schedule(&c, late, late + 100000) >= late);
	assert(c.locked);
	int64_t now = wake + 350000000;
	assert(pacific_schedule(&c, now, now + 7500000) == now + 7500000);
	assert(!c.locked);
	pacific_observe(&c, now + 1, now, 1);
	pacific_observe(&c, -2, now, 1);
	pacific_observe(&c, now - 180000000, now, 1);
	assert(c.anchor < wake);
	pacific_observe(&c, now - 20000000, now, 2);
	assert(c.source == 2 && !c.updates);
}

int
main(void)
{
	for (int64_t phase = 0; phase < 14000000; phase += 500000) {
		drive(13903800, phase);
		drive(13888889, phase);
		drive(13951500, phase);
	}
	return 0;
}
