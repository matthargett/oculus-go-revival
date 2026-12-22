// SPDX-License-Identifier: MIT
// Optional experiment on the pinned one-command-buffer Monado renderer.
#pragma once

struct pacific_prebegin
{
	VkCommandPool pool;
	VkCommandBuffer cmd;
	VkQueryPool query;
	int64_t frame;
	bool compute, consumed;
};

// A prepared recording is consumed at most once. Returning false re-enters
// the normal reset-pool path, which discards an unused recording.
static inline bool
pacific_prebegin_take(struct pacific_prebegin *p, const struct render_resources *r,
                      int64_t frame, bool compute)
{
	bool valid = p->cmd && p->cmd == r->cmd && p->pool == r->cmd_pool &&
	             p->query == r->query_pool && p->compute == compute &&
	             p->frame >= 0 && frame > 0 && frame - 1 == p->frame;
	*p = (struct pacific_prebegin){.consumed = valid};
	return valid;
}

static inline void
pacific_prebegin_prepare(struct pacific_prebegin *p, const struct pacific_frame *f,
                         const struct pacific_clock *clock, struct render_gfx *gfx,
                         struct render_compute *cs, bool compute)
{
	// Wait for the normal pose path if phase isn't locked or little idle
	// time remains before the estimated next wake.
	if (!f->ok || !f->warp || !f->layers || f->source <= 0 || !f->mode) {
		return;
	}
	const int64_t now = os_monotonic_get_ns();
	if (f->mode < 4 || !clock->locked || !clock->source || clock->period < 13600000 || clock->period > 14200000 ||
	    clock->wake <= 0 || now < clock->wake || now - clock->wake > clock->period - 2000000) {
		PACIFIC_LOG("B %ld 0 0 0 0 0 0 %d", f->id, (int)p->consumed);
		return;
	}

	struct render_resources *r = compute ? cs->r : gfx->r;
	struct rusage a, b;
	bool have_usage = getrusage(RUSAGE_THREAD, &a) == 0;
	int64_t cpu_start = pacific_thread_ns();
	int64_t start = os_monotonic_get_ns();
	// Both helpers touch ONLY the existing command pool, command buffer
	// and timestamp query pool. Never encode views, attachments or draws
	// here. No image or pose from this frame is carried to the next.
	bool ok = compute ? render_compute_begin(cs) : render_gfx_begin(gfx);
	int64_t elapsed = os_monotonic_get_ns() - start;
	int64_t cpu_end = pacific_thread_ns();
	have_usage = have_usage && getrusage(RUSAGE_THREAD, &b) == 0;

	if (ok) {
		*p = (struct pacific_prebegin){r->cmd_pool, r->cmd, r->query_pool, f->id, compute, p->consumed};
	}
	PACIFIC_LOG("B %ld %ld %ld %ld %ld %ld %d %d",
	            f->id, start, elapsed, cpu_end >= cpu_start && cpu_start >= 0 ? cpu_end - cpu_start : -1,
	            have_usage ? b.ru_minflt - a.ru_minflt : -1L,
	            have_usage ? b.ru_majflt - a.ru_majflt : -1L, (int)ok, (int)p->consumed);
}
