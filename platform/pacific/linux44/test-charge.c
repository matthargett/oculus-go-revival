/* SPDX-License-Identifier: GPL-2.0-only */
/* Run with -I<patched-kernel>/drivers/power/supply/qcom on the host. */
#include <assert.h>
#include <stdio.h>
#include "pacific-charge.h"

static const struct pacific_charge_table stock = {
	{ 0, 150 },
	{ 0, 200, 300, 1100 },
	{ 3900, 3800, 3600, 3600 },
	{
		1400, 4160, 1000, 4160, 1000, 4160, 500, 4160,
		800, 4160, 500, 4160, 800, 3600, 500, 3600,
		1400, 4160, 1000, 4160, 1200, 4160, 800, 4160,
		800, 4160, 800, 4160, 800, 3600, 800, 3600
	}
};

int main(void)
{
	struct pacific_charge_table bad;
	struct pacific_charge_sample s;
	const unsigned int *limit;
	const int ages[] = {1, 199, 200, 299, 300, 1099, 1100, 65535};
	const int temperatures[] = {51, 149, 150, 439};
	unsigned int age, temp, high, i, j, cases = 0, coverage = 0;

	assert(pacific_charge_valid(&stock));
	for (i = 0; i < 32; ++i) {
		bad = stock;
		++bad.limits[i];
		assert(!pacific_charge_valid(&bad));
		bad.limits[i] = 0;
		assert(!pacific_charge_valid(&bad));
	}
	for (i = 0; i < 4; ++i) {
		bad = stock;
		++bad.mv[i];
		assert(!pacific_charge_valid(&bad));
		bad = stock;
		++bad.cycles[i];
		assert(!pacific_charge_valid(&bad));
	}
	bad = stock;
	bad.temp[1]--;
	assert(!pacific_charge_valid(&bad));

	for (i = 0; i < sizeof(ages) / sizeof(*ages); ++i) {
		s.cycles = ages[i];
		age = i / 2;
		for (j = 0; j < sizeof(temperatures) / sizeof(*temperatures); ++j) {
			s.temp_decic = temperatures[j];
			temp = j / 2;
			for (s.mv = 3200; s.mv <= 4160; ++s.mv) {
				unsigned int row = (temp * 4 + age) * 2;
				unsigned int legacy = row + (s.mv >= 3900);

				high = (unsigned int)s.mv >= stock.mv[age];
				limit = pacific_charge_limit(&stock, &s);
				assert(limit == stock.limits + 2 * (row + high));
				/* Never exceed 3.18's first-threshold behavior. */
				assert(limit[0] <= stock.limits[2 * legacy]);
				assert(limit[1] <= stock.limits[2 * legacy + 1]);
				coverage |= 1u << (row + high);
				++cases;
			}
		}
	}
	assert(coverage == 0xffff);
	s.mv = 3500;
	s.temp_decic = 50;
	assert(!pacific_charge_limit(&stock, &s));
	s.temp_decic = 440;
	s.mv = 3500;
	assert(!pacific_charge_limit(&stock, &s));
	s.temp_decic = 200;
	s.cycles = 0;
	assert(!pacific_charge_limit(&stock, &s));
	s.cycles = 65536;
	assert(!pacific_charge_limit(&stock, &s));
	s.cycles = 110;
	s.mv = 0;
	assert(!pacific_charge_limit(&stock, &s));
	s.mv = 4161;
	assert(!pacific_charge_limit(&stock, &s));
	printf("%u charge selections, all 16 stages, table and sample rejection passed\n",
	       cases);
	return 0;
}
