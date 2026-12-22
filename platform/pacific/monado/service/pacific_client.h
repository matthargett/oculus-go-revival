// SPDX-License-Identifier: MIT
// Opt-in Android OpenXR call timing. No changes to API arguments or results.
#pragma once
#include <android/log.h>
#include <inttypes.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

struct pacific_call
{
	char api;
	int64_t start, cpu;
};

static inline int64_t
pacific_clock(clockid_t clock_id)
{
	struct timespec t;
	if (clock_gettime(clock_id, &t) != 0) {
		return -1;
	}
	return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

struct pacific_batch
{
	size_t used;
	char text[1536];
};

#ifdef PACIFIC_CLIENT_IMPLEMENTATION
_Thread_local struct pacific_batch pacific_calls;
#else
extern _Thread_local struct pacific_batch pacific_calls;
#endif

static inline void
pacific_end(struct pacific_call *call)
{
	int64_t end = pacific_clock(CLOCK_MONOTONIC);
	int64_t cpu = pacific_clock(CLOCK_THREAD_CPUTIME_ID);
	struct pacific_batch *b = &pacific_calls;
	// Each entry fits in 86 bytes even with four signed 64-bit values.
	int n = snprintf(b->text + b->used, sizeof(b->text) - b->used,
	                 " %c,%" PRId64 ",%" PRId64 ",%" PRId64 ",%" PRId64,
	                 call->api, call->start, end, call->cpu, cpu);
	if (n < 0 || (size_t)n >= sizeof(b->text) - b->used) {
		b->used = 0;
		return;
	}
	b->used += (size_t)n;
	if (call->api == 'E' || sizeof(b->text) - b->used < 96) {
		__android_log_print(ANDROID_LOG_INFO, "PacificM", "R %d %d%s", getpid(), gettid(), b->text);
		b->used = 0;
	}
}

#define PACIFIC_CLIENT_CALL(id)                                                                                       \
	struct pacific_call call_probe __attribute__((cleanup(pacific_end))) = {                                        \
	    id, pacific_clock(CLOCK_MONOTONIC), pacific_clock(CLOCK_THREAD_CPUTIME_ID)}
