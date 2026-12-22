// SPDX-License-Identifier: MIT
// Compile with the phase header from the prepared compositor/main.
#include <pacific_phase.h>
#include <assert.h>

static int64_t
cycle(struct pacific_clock *c, int64_t gpu, int64_t work, bool active)
{
	int64_t now = c->wake + work;
	c->anchor = now - 30000000;
	pacific_overrun(c, gpu, work, active);
	return pacific_schedule(c, now, now + 1000000) - now;
}

int
main(void)
{
	struct pacific_clock c = {.wake = 1000000000, .locked = true, .updates = 4, .period = 13903800};
	for (int i = 0; i < 32; i++) {
		assert(cycle(&c, 4508000, 6140000, true) > 0);
		assert(cycle(&c, 4508000, 16200000, true) > 0);
		assert(cycle(&c, 14600000, 16200000, false) > 0);
		assert(cycle(&c, 0, 16200000, true) > 0);
		assert(!c.overruns && !c.recovered);
	}
	for (int i = 0; i < 2; i++) {
		assert(cycle(&c, 14480000, 16048000, true) > 0);
	}
	for (int i = 0; i < 16; i++) {
		assert(cycle(&c, 15567000, 18237000, true) == 0);
		assert(c.recovered > 9000000 && c.recovered < c.period);
	}
	assert(c.cooldown == 48);
	for (int i = 0; i < 48; i++) {
		assert(cycle(&c, 15567000, 18237000, true) > 0);
		assert(!c.recovered);
	}
	assert(cycle(&c, 15567000, 18237000, true) > 0);
	assert(cycle(&c, 15567000, 18237000, true) == 0);
	assert(cycle(&c, 15567000, 26500000, true) > 0);
	assert(cycle(&c, 4508000, 6140000, true) > 0);
	assert(!c.overruns && !c.recovered);
	c.overruns = 3;
	c.anchor = 1;
	assert(pacific_schedule(&c, c.wake + 18000000, 123) == 123);
	assert(!c.overruns && !c.recovered);
}
