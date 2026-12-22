// SPDX-License-Identifier: MIT
// Optional diagnostic for the Pacific 64-bit Android RAM service.
#pragma once
#include <sched.h>
#include <sys/resource.h>
#include <time.h>

enum pacific_stage
{
	PS_LOOKUP, PS_VIEW, PS_BEGIN, PS_DRAW, PS_END,
	PS_FENCE, PS_PREPARE, PS_HINT, PS_LOCK, PS_SUBMIT, PS_PRESENT,
	PS_COUNT,
};

struct pacific_stages
{
	struct rusage usage;
	int cpu, last_cpu, error;
	int64_t mono, running;
	int64_t elapsed[PS_COUNT], active[PS_COUNT];
};

static inline int64_t
pacific_thread_ns(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts)) {
		return -1;
	}
	return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static inline int64_t
pacific_stages_begin(struct pacific_stages *s)
{
	s->cpu = sched_getcpu();
	s->error = getrusage(RUSAGE_THREAD, &s->usage);
	s->running = pacific_thread_ns();
	return s->mono = os_monotonic_get_ns();
}

static inline int64_t
pacific_stage(struct pacific_stages *s, enum pacific_stage stage)
{
	int64_t running = pacific_thread_ns(), now = os_monotonic_get_ns();
	if (s->running < 0 || running < s->running || now < s->mono) {
		s->error = -1;
	}
	s->active[stage] = running - s->running;
	s->elapsed[stage] = now - s->mono;
	s->running = running;
	return s->mono = now;
}

// Counters span lookup through the host queue submission only. Do not
// include the swapchain present or the subsequent GPU completion wait.
static inline void
pacific_stages_queued(struct pacific_stages *s)
{
	struct rusage u;
	if (getrusage(RUSAGE_THREAD, &u)) {
		s->error = -1;
		return;
	}
	s->last_cpu = sched_getcpu();
	s->usage.ru_nvcsw = u.ru_nvcsw - s->usage.ru_nvcsw;
	s->usage.ru_nivcsw = u.ru_nivcsw - s->usage.ru_nivcsw;
	s->usage.ru_minflt = u.ru_minflt - s->usage.ru_minflt;
	s->usage.ru_majflt = u.ru_majflt - s->usage.ru_majflt;
}

// Emit after retirement. Never log while holding the Vulkan queue lock.
static inline void
pacific_stages_log(struct pacific_stages *s, const struct pacific_frame *f)
{
	if (s->error || !f->pose || !f->source || !f->layers || !f->ok) {
		return;
	}
#define PS_SAMPLE(i) s->elapsed[i], s->active[i]
	PACIFIC_LOG("Z %ld %ld %d %d %ld %ld %ld %ld "
	            "%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld "
	            "%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld",
	            f->id, f->pose, s->cpu, s->last_cpu,
	            s->usage.ru_nvcsw, s->usage.ru_nivcsw, s->usage.ru_minflt, s->usage.ru_majflt,
	            PS_SAMPLE(PS_LOOKUP), PS_SAMPLE(PS_VIEW), PS_SAMPLE(PS_BEGIN), PS_SAMPLE(PS_DRAW),
	            PS_SAMPLE(PS_END), PS_SAMPLE(PS_FENCE), PS_SAMPLE(PS_PREPARE), PS_SAMPLE(PS_HINT),
	            PS_SAMPLE(PS_LOCK), PS_SAMPLE(PS_SUBMIT), PS_SAMPLE(PS_PRESENT));
#undef PS_SAMPLE
}
