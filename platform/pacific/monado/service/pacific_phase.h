// SPDX-License-Identifier: MIT
#pragma once

#include <stdbool.h>
#include <stdint.h>

// All access is from Monado's system compositor thread. Times are ns.
// Source 1 is an ANativeWindow display fence. Source 2 is WSI feedback.
struct pacific_clock
{
	int64_t anchor, period, wake, adjustment, correction;
	unsigned source, updates;
	bool locked;
};

static inline void
pacific_observe(struct pacific_clock *clock, int64_t present, int64_t now, unsigned source)
{
	// Pending, future and stale timestamps are not phase measurements.
	if (present <= clock->anchor || present > now || now - present > 150000000) {
		return;
	}
	const int64_t delta = present - clock->anchor;
	if (!clock->anchor || delta > 120000000) {
		clock->anchor = present;
		clock->period = 13888889;
		clock->updates = 0;
		clock->correction = 0;
		clock->source = source;
		return;
	}

	// A missed display does not mean the panel halved its refresh rate.
	const int64_t scans = (delta + clock->period / 2) / clock->period;
	if (scans < 1 || scans > 8) {
		return;
	}
	const int64_t sample = delta / scans;
	if (sample < 13600000 || sample > 14200000) {
		return;
	}
	clock->period += (sample - clock->period) / 8;
	clock->anchor = present;
	clock->source = source;
	++clock->updates;
}

static inline int64_t
pacific_schedule(struct pacific_clock *clock, int64_t now, int64_t fallback)
{
	const int64_t period = clock->period;
	clock->locked = false;
	clock->adjustment = 0;
	// No extra wait for a first estimate or missing presentation feedback.
	if (clock->updates < 2 || now < clock->anchor || now - clock->anchor > 150000000 ||
	    !clock->wake || clock->wake > now || now - clock->wake > 120000000) {
		clock->wake = fallback;
		return fallback;
	}

	// Target a wakeup 7.75 ms before the panel edge. On this Android
	// build the surface is normally presented one scan after that edge.
	// Slew by <=100 us per scan so existing client predictions remain
	// eligible under the multi-compositor's half-ms latch tolerance.
	const int64_t next = clock->wake + period;
	const int64_t phase = (clock->anchor - 7750000 - next) % period;
	int64_t step = phase > period / 2 ? phase - period : phase < -period / 2 ? phase + period : phase;
	step = step > 100000 ? 100000 : step < -100000 ? -100000 : step;
	int64_t wake = next + step;
	if (wake < now) {
		// A short overrun can still hit this slot. Never spin or replay
		// missed slots, including after a long client/driver stall.
		const int64_t behind = now - wake;
		if (behind > 500000) {
			wake += ((behind + period - 1) / period) * period;
		} else {
			wake = now;
		}
	}
	clock->wake = wake;
	clock->locked = true;
	clock->adjustment = step;
	return wake;
}
