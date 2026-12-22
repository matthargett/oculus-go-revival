// SPDX-License-Identifier: MIT
#include <assert.h>
#include "pacific_budget.h"

static int64_t
filter(int64_t previous, int64_t measured, int64_t period)
{
	return (4 * previous + pacific_stage(previous, measured, period)) / 5;
}

int
main(void)
{
	const int64_t p = 13903800;
	int64_t draw = 13000000;
	assert(pacific_stage(draw, -1, p) == draw);
	assert(pacific_stage(draw, draw, 0) == draw);
	assert(pacific_stage(draw, 9000000, p) == 9000000);
	assert(pacific_budget(16000000, p) == 16000000);
	// First Sponza XR draw, followed by a scene upload on frame 101.
	for (int i = 0; i < 2; ++i) {
		int64_t trial = filter(draw, i ? 5228649000 : 880800000, p);
		assert(trial - draw <= 2 * p / 5);
		assert(filter(trial, draw, p) < trial);
	}
	// A sustained slow client can still update the estimate.
	for (int i = 0; i < 25; i++) {
		draw = filter(draw, 75000000, p);
	}
	assert(draw > 70000000);
	assert(pacific_budget(draw, p) + p < 4 * 13888889);
	// A saturated work budget still allows one display slot per call.
	int64_t budget = pacific_budget(draw, p);
	int64_t previous = 0;
	for (int i = 0; i < 80; ++i) {
		int64_t now = i * p;
		int64_t target = now;
		while (target <= previous + p / 2 || target <= now + budget) {
			target += p;
		}
		if (i) {
			assert(target - previous == p);
		}
		previous = target;
	}
	return 0;
}
