// SPDX-License-Identifier: MIT
// Optional feedback to the Pacific kernel. System compositor thread only.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

struct pacific_deadline
{
	int fd;
	bool enabled, active;
	int64_t recheck, reopen, gpu, previous, offered;
	uint64_t sent, missed, errors;
	int64_t cost, peak;
};

// The fake pacer's desired timestamp is a queueing target. Estimate the
// next latch boundary from the last measured scan and this slot's phase.
// A late submit must never roll a hint forward to an unrelated scan.
static inline int64_t
pacific_deadline_edge(const struct pacific_clock *c, int64_t now)
{
	const int64_t p = c->period;
	if (!c->locked || !c->source || p < 13600000 || p > 14200000 ||
	    c->anchor <= 0 || c->anchor > now || now - c->anchor > 150000000 ||
	    c->wake <= 0 || c->wake > now || now - c->wake > p) {
		return 0;
	}
	const int64_t nominal = c->wake - c->anchor + 7750000;
	const int64_t scans = (nominal + p / 2) / p;
	const int64_t left = scans * p - (now - c->anchor);
	return left > 0 && left <= p && now <= INT64_MAX - left ? now + left : 0;
}

static inline bool
pacific_deadline_enabled(void)
{
	int fd = open("/data/local/tmp/apptest/warp-deadline-enabled",
	              O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0) {
		return false;
	}
	char value[3];
	ssize_t n = read(fd, value, sizeof(value));
	close(fd);
	return n == 2 && value[0] == '1' && value[1] == '\n';
}

static inline void
pacific_deadline_stop(struct pacific_deadline *d)
{
	if (d->fd >= 0) {
		if (d->active) {
			ssize_t ret = pwrite(d->fd, "0 0 0\n", 6, 0);
			PACIFIC_LOG("deadline stop sent=%" PRIu64 " missed=%" PRIu64 " errors=%" PRIu64
			            " clear=%d", d->sent, d->missed, d->errors, ret == 6);
		}
		close(d->fd);
		d->fd = -1;
	}
	d->active = false;
	d->gpu = d->previous = d->offered = 0;
}

static inline void
pacific_deadline_submit(struct pacific_deadline *d, const struct pacific_clock *c, const struct pacific_frame *f)
{
	d->offered = 0;
	if (f->mode < 4 || !f->warp || !f->layers || f->source <= 0 || !c->locked) {
		pacific_deadline_stop(d);
		d->recheck = 0;
		return;
	}
	int64_t now = os_monotonic_get_ns();
	if (now >= d->recheck) {
		d->recheck = now + 1000000000;
		d->enabled = pacific_deadline_enabled();
		if (!d->enabled) {
			pacific_deadline_stop(d);
		}
	}
	if (!d->enabled || now < d->reopen) {
		return;
	}
	if (d->fd < 0) {
		d->fd = open("/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline",
		             O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
		if (d->fd < 0) {
			d->reopen = now + 1000000000;
			if (++d->errors == 1) {
				PACIFIC_LOG("deadline open errno=%d", errno);
			}
			return;
		}
	}

	now = os_monotonic_get_ns();
	const int64_t edge = pacific_deadline_edge(c, now);
	if (!edge) {
		++d->missed;
		return;
	}
	int64_t gpu = d->gpu;
	if (gpu <= 0 || gpu > 100000000 || d->previous <= 0 ||
	    now < d->previous || now - d->previous > 3 * c->period) {
		gpu = 0;
	}
	char line[80];
	int len = snprintf(line, sizeof(line), "%" PRId64 " %" PRId64 " %" PRId64 "\n",
	                   edge, gpu, c->period);
	if (len <= 0 || (size_t)len >= sizeof(line)) {
		return;
	}
	ssize_t ret = pwrite(d->fd, line, (size_t)len, 0);
	if (ret != len) {
		const int err = ret < 0 ? errno : EIO;
		// A preempted caller can miss one slot. Never repeat a late
		// write or suppress the following fresh scan on ERANGE.
		if (err == ERANGE || err == ETIME || err == ETIMEDOUT) {
			++d->missed;
			return;
		}
		if (++d->errors == 1) {
			PACIFIC_LOG("deadline write errno=%d", err);
		}
		pacific_deadline_stop(d);
		d->reopen = now + 1000000000;
		return;
	}
	d->cost = os_monotonic_get_ns() - now;
	if (d->cost > d->peak) {
		d->peak = d->cost;
	}
	++d->sent;
	d->active = true;
	d->offered = edge;
	d->gpu = gpu;
}

static inline void
pacific_deadline_complete(struct pacific_deadline *d, const struct pacific_frame *f)
{
	// Keep logging off the critical path from pose sampling to submission.
	if (d->offered && (d->sent == 1 || !(d->sent % 72))) {
		PACIFIC_LOG("Y %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64
		            " %" PRIu64 " %" PRIu64 " %" PRIu64,
		            f->id, d->offered, d->gpu, d->cost, d->peak, d->sent, d->missed, d->errors);
		d->peak = 0;
	}
	d->previous = f->submit;
	d->gpu = f->ok && f->warp && f->layers && f->source > 0 && f->gpu > 0 &&
	                 f->done >= f->submit && f->gpu <= f->done - f->submit
	             ? f->gpu : 0;
}
