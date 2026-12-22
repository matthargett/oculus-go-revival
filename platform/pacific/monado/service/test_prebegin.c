// SPDX-License-Identifier: MIT
// Exercise the guard and one-shot recording with fake Vulkan handles.
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>

#ifndef RUSAGE_THREAD
#define RUSAGE_THREAD 1
#endif


// Model Android's 64-bit ABI for the log format.
#define int64_t long

typedef unsigned VkCommandPool, VkCommandBuffer, VkQueryPool;
struct render_resources
{
	VkCommandPool cmd_pool;
	VkCommandBuffer cmd;
	VkQueryPool query_pool;
};
struct render_gfx { struct render_resources *r; };
struct render_compute { struct render_resources *r; };
struct pacific_clock { bool locked; int source; int64_t wake, period; };
struct pacific_frame { int64_t id, source; int mode, layers, ok, warp; };

static int starts[2];
static bool deny;
static int64_t fake_now, cpu;
static char output[200];

static bool
begin(struct render_resources *r, bool compute)
{
	assert(r && r->cmd == 22);
	starts[compute]++;
	fake_now += 500000;
	cpu += 450000;
	return !deny;
}

static int
usage(int who, struct rusage *p)
{
	assert(who == RUSAGE_THREAD);
	p->ru_minflt = 4 * (starts[0] + starts[1]);
	p->ru_majflt = 0;
	return 0;
}

#define os_monotonic_get_ns() fake_now
#define pacific_thread_ns() cpu
#define getrusage usage
#define render_compute_begin(c) begin((c)->r, true)
#define render_gfx_begin(g) begin((g)->r, false)
#define PACIFIC_LOG(...) snprintf(output, sizeof(output), __VA_ARGS__)
#include "pacific_prebegin.h"

int
main(void)
{
	struct render_resources resources = {11, 22, 33};
	struct render_gfx gfx = {&resources};
	struct render_compute cs = {&resources};
	struct pacific_frame f = {123, 200, 6, 1, 1, 1};
	struct pacific_clock c = {true, 1, 100000000, 13900000};
	struct pacific_prebegin p = {0};

	assert(!pacific_prebegin_take(&p, &resources, f.id, false));
	fake_now = c.wake + 7800000;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	assert(!strcmp(output, "B 123 107800000 500000 450000 4 0 1 0"));
	assert(starts[0] == 1 && !starts[1]);
	struct pacific_prebegin saved = p;

	// Matching resources are usable only once and only in the next frame.
	assert(pacific_prebegin_take(&p, &resources, 124, false));
	f.id++;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, true);
	assert(!strcmp(output, "B 124 108300000 500000 450000 4 0 1 1"));
	assert(starts[0] == 1 && starts[1] == 1);
	assert(pacific_prebegin_take(&p, &resources, 125, true));
	assert(!pacific_prebegin_take(&p, &resources, 125, true));
	p = saved;
	assert(!pacific_prebegin_take(&p, &resources, 125, false));
	p = saved;
	assert(!pacific_prebegin_take(&p, &resources, 124, true));
	for (int i = 0; i < 3; ++i) {
		struct render_resources other = resources;
		if (i == 0) other.cmd++;
		if (i == 1) other.cmd_pool++;
		if (i == 2) other.query_pool++;
		p = saved;
		assert(!pacific_prebegin_take(&p, &other, 124, false));
		assert(!pacific_prebegin_take(&p, &resources, 124, false));
	}

	// Refuse stale phase, insufficient slack and failed or inactive frames.
	c.locked = false;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	assert(!strcmp(output, "B 124 0 0 0 0 0 0 0"));
	c.locked = true;
	fake_now = c.wake + c.period - 1999999;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	fake_now = c.wake + 7000000;
	f.ok = 0;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	f.ok = 1;
	f.source = 0;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	assert(starts[0] == 1 && !p.cmd);

	// Failure must not suppress a regular reset in the next frame.
	f.source = 200;
	deny = true;
	pacific_prebegin_prepare(&p, &f, &c, &gfx, &cs, false);
	assert(!strcmp(output, "B 124 107000000 500000 450000 4 0 0 0"));
	assert(!pacific_prebegin_take(&p, &resources, 125, false));
	return 0;
}
