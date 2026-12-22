// SPDX-License-Identifier: MIT
// No thread-affinity changes on the host.
#include <assert.h>
#include <errno.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

static unsigned mask, sets;
static bool deny;
static int
read_mask(pid_t thread, size_t size, unsigned *p)
{
	assert(thread == 0 && size == sizeof(mask));
	*p = mask;
	return 0;
}

static int
set_mask(pid_t thread, size_t size, const unsigned *p)
{
	assert(thread == 0 && size == sizeof(mask));
	sets++;
	if (deny) {
		errno = EPERM;
		return -1;
	}
	mask = *p;
	return 0;
}

#define cpu_set_t unsigned
#undef CPU_ZERO
#define CPU_ZERO(p) (*(p) = 0)
#undef CPU_SET
#define CPU_SET(n, p) (*(p) |= 1u << (n))
#undef CPU_EQUAL
#define CPU_EQUAL(p, q) (*(p) == *(q))
#define sched_getaffinity read_mask
#define sched_setaffinity set_mask
#define U_LOG_I(...) ((void)0)
#define U_LOG_W(...) ((void)0)
#include "pacific_warp_cpus.h"

int
main(void)
{
	struct pacific_warp_cpus pref = {0};
	mask = 12;
	pacific_warp_cpus_enter(&pref);
	pacific_warp_cpus_leave(&pref);
	assert(mask == 12 && !sets);
	mask = 15;
	deny = true;
	pacific_warp_cpus_enter(&pref);
	pacific_warp_cpus_enter(&pref);
	pacific_warp_cpus_leave(&pref);
	assert(mask == 15 && sets == 1);
	deny = false;
	pacific_warp_cpus_enter(&pref);
	pacific_warp_cpus_enter(&pref);
	assert(mask == 3 && sets == 2);
	pacific_warp_cpus_leave(&pref);
	assert(mask == 15 && sets == 3);
	pacific_warp_cpus_enter(&pref);
	mask = 1;
	pacific_warp_cpus_leave(&pref);
	assert(mask == 1 && sets == 4);
	return 0;
}
