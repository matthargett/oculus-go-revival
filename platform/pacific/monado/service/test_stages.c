// SPDX-License-Identifier: MIT
// Test thread CPU and context deltas without an Android build.
#define _GNU_SOURCE
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sched.h>
#include <sys/resource.h>
#include <time.h>

// Android LP64 uses long for int64_t. macOS does not.
#define int64_t long
#ifndef RUSAGE_THREAD
#define RUSAGE_THREAD 1
#endif
struct pacific_frame
{
	int64_t id, pose, source, layers, ok;
};

static long counter;
static int64_t wall, active;
static int failed;
static char output[512];

static int
read_cpu_time(clockid_t which, struct timespec *t)
{
	assert(which == CLOCK_THREAD_CPUTIME_ID);
	t->tv_sec = active / 1000000000;
	t->tv_nsec = active % 1000000000;
	return failed;
}

static int
read_usage(int who, struct rusage *u)
{
	assert(who == RUSAGE_THREAD);
	u->ru_nvcsw = counter;
	u->ru_nivcsw = 2 * counter;
	u->ru_minflt = 3 * counter;
	u->ru_majflt = 4 * counter;
	return 0;
}

#define PACIFIC_LOG(...) snprintf(output, sizeof(output), __VA_ARGS__)
#define sched_getcpu() ((int)counter)
#define clock_gettime read_cpu_time
#define getrusage read_usage
#define os_monotonic_get_ns() wall
#include "pacific_stages.h"

int
main(void)
{
	struct pacific_stages s = {0};
	struct pacific_frame f = {42, 100, 1, 1, 1};
	wall = f.pose;
	active = 999999999;
	counter = 1;
	assert(pacific_stages_begin(&s) == 100);
	for (int i = 0; i < PS_COUNT; ++i) {
		wall += 10 + i;
		active += 2 + i;
		assert(pacific_stage(&s, i) == wall);
		if (i == PS_SUBMIT) {
			counter++;
			pacific_stages_queued(&s);
		}
	}
	pacific_stages_log(&s, &f);
	assert(!strcmp(output, "Z 42 100 1 2 1 2 3 4 10 2 11 3 12 4 13 5 14 6 15 7 16 8 17 9 18 10 19 11 20 12"));
	*output = 0;
	f.ok = 0;
	pacific_stages_log(&s, &f);
	assert(!*output);
	f.ok = 1;
	failed = 1;
	pacific_stages_begin(&s);
	pacific_stage(&s, PS_LOOKUP);
	pacific_stages_log(&s, &f);
	assert(!*output);
	return 0;
}
