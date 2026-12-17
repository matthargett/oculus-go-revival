#!/bin/sh
# Test the production 4.4 strobe calculations without a kernel build or hardware.
# Usage: sh test-pacific-panel.sh /path/to/patched-kernel
set -eu
src="${1:?expected patched kernel root}/drivers/video/fbdev/msm"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-bl.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/linux"
cat > "$tmp/linux/types.h" <<'C'
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;
typedef uint64_t u64;
C
cat > "$tmp/linux/math64.h" <<'C'
static inline u64 div64_u64(u64 a, u64 b) { return a / b; }
C
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <stdio.h>
#include "mdss_pacific.h"

int main(void)
{
	/* BOE/JDI native 60, native 72, and 72 with VFP extended for 60.
	 * The BOE native and dynamic 60 Hz timings differ. */
	static const struct {
		u32 rows, full_start, full_width;
	} cases[] = {
		{4740, 0x215, 0x76}, {4183, 0x1d6, 0x68}, {5019, 0x234, 0x7d},
		{5126, 0x240, 0x80}, {4272, 0x1e0, 0x6a}, {5126, 0x240, 0x80},
	};
	u32 i, rows, start, width, level, duty, last, high, checked = 0;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		rows = cases[i].rows;
		assert(pacific_pulse(rows, 4095, 4095, 1000, 10000,
				      &start, &width));
		assert(start == cases[i].full_start);
		assert(width == cases[i].full_width);
		for (duty = 0; duty <= 20; duty++) {
			last = 0;
			for (level = 0; level <= 4095; level++) {
				assert(pacific_pulse(rows, level, 4095,
					duty * 100, 10000, &start, &width));
				high = (rows * level * duty) / (4095 * 100);
				assert(start < 1024 && width <= 255);
				assert(width >= last);
				assert(start * 8 + width * 4 <= rows);
				if (high < 1024) {
					assert(start == (rows - high) / 8);
					assert(width == high / 4);
				} else {
					assert(width == 255);
				}
				last = width;
				checked++;
			}
		}
	}

	assert(!pacific_duty_valid(21, 100));
	assert(!pacific_duty_valid(0, 99));
	assert(!pacific_duty_valid(1000, 4999));
	assert(!pacific_pulse(0, 1, 4095, 10, 100, &start, &width));
	assert(!pacific_pulse(8192, 1, 4095, 10, 100, &start, &width));
	assert(!pacific_pulse(4183, 4096, 4095, 10, 100, &start, &width));
	assert(!pacific_pulse(4183, 0, 0, 10, 100, &start, &width));
	assert(pacific_pulse(4183, 4095, 4095, UINT32_MAX / 5,
			      UINT32_MAX, &start, &width));
	assert(width == 209);
	printf("Pacific pulse arithmetic passed %u vectors and boundary checks\n",
	       checked);
	return 0;
}
C
"${HOSTCC:-cc}" -std=c99 -Wall -Wextra -Werror -I"$tmp" -I"$src" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
