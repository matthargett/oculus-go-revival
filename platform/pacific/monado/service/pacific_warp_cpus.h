// SPDX-License-Identifier: MIT
// Compile-time RAM experiment for the four-core Pacific guest only.
#pragma once
#include <errno.h>
#include <sched.h>
#include <stdbool.h>

struct pacific_warp_cpus
{
	bool tried, changed;
	cpu_set_t original, requested;
};

static inline void
pacific_warp_cpus_enter(struct pacific_warp_cpus *p)
{
	if (p->tried) {
		return;
	}
	p->tried = true;
	cpu_set_t all;
	CPU_ZERO(&all);
	for (int i = 0; i < 4; ++i) {
		CPU_SET(i, &all);
	}
	if (sched_getaffinity(0, sizeof(p->original), &p->original) ||
	    !CPU_EQUAL(&all, &p->original)) {
		U_LOG_I("Pacific warp preference skipped (initial affinity)");
		return;
	}
	CPU_ZERO(&p->requested);
	CPU_SET(0, &p->requested);
	CPU_SET(1, &p->requested);
	if (sched_setaffinity(0, sizeof(p->requested), &p->requested)) {
		U_LOG_I("Pacific warp preference unavailable, errno %d", errno);
		return;
	}
	p->changed = true;
	cpu_set_t observed;
	if (!sched_getaffinity(0, sizeof(observed), &observed) && CPU_EQUAL(&observed, &p->requested)) {
		U_LOG_I("Pacific warp CPUs 0-1 verified");
	} else {
		U_LOG_W("Pacific warp placement unconfirmed");
	}
}

static inline void
pacific_warp_cpus_leave(struct pacific_warp_cpus *p)
{
	if (p->changed) {
		// Never override an external placement change or extend an
		// initial subset. Reset this thread only, after session stop.
		cpu_set_t current;
		if (sched_getaffinity(0, sizeof(current), &current) ||
		    !CPU_EQUAL(&current, &p->requested)) {
			U_LOG_I("Pacific warp placement changed externally, retaining it");
		} else if (sched_setaffinity(0, sizeof(p->original), &p->original) ||
		           sched_getaffinity(0, sizeof(current), &current) ||
		           !CPU_EQUAL(&current, &p->original)) {
			U_LOG_W("Pacific warp affinity restore unconfirmed");
		} else {
			U_LOG_I("Pacific warp CPUs 0-3 restored");
		}
	}
	p->tried = p->changed = false;
}
