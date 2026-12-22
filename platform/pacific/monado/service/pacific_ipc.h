// SPDX-License-Identifier: MIT
// Android RAM guest. Request bits change independently between clients.
#pragma once
#include <android/log.h>
#include <sys/resource.h>
#include <fcntl.h>
#include <sys/prctl.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

enum { PACIFIC_WAIT = 1, PACIFIC_WAKE = 2, PACIFIC_NICE = 4 };

static inline int
pacific_ipc_mask(void)
{
	char option[4] = {0};
	int fd = open("/data/local/tmp/apptest/ipc-mode", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0) {
		return 11;
	}
	ssize_t count = read(fd, option, sizeof(option));
	close(fd);
	if (count > 0 && option[count - 1] == '\n') {
		count--;
	}
	if (count == 1 && option[0] >= '0' && option[0] <= '9') {
		return option[0] - '0';
	}
	if (count == 2 && option[0] >= '1' && option[0] <= '3' && option[1] >= '0' && option[1] <= '9') {
		int value = (option[0] - '0') * 10 + option[1] - '0';
		return value <= 31 ? value : 11;
	}
	return 11;
}

// Run on the service's per-client thread only after session setup. Do
// not change the class, affinity or priority of compositor or GPU work.
static inline void
pacific_ipc_priority(int mode)
{
	static _Thread_local int last = -1, original;
	if (last == mode) {
		return;
	}
	errno = 0;
	int current = getpriority(PRIO_PROCESS, 0);
	int error = errno;
	if (last < 0) {
		original = current;
	}
	int target = (mode & PACIFIC_NICE) && original > -4 ? -4 : original;
	if (!error && target != current && (current == original || current == -4) &&
	    setpriority(PRIO_PROCESS, 0, target) != 0) {
		error = errno;
	}
	__android_log_print(ANDROID_LOG_INFO, "PacificM", "J %d %d %d %d %d %d", getpid(), gettid(),
	                    mode, original, getpriority(PRIO_PROCESS, 0), error);
	last = mode;
}

struct pacific_chrome
{
	int tid, saved, requested;
	bool checked;
};

static inline void
pacific_chrome_priority(struct pacific_chrome *state, bool start)
{
	if (start && state->checked) {
		return;
	}
	if (!start && !state->tid) {
		state->checked = false;
		return;
	}
	int tid = gettid();
	if (!start && tid != state->tid) {
		return;
	}
	if (start) {
		state->checked = true;
		char name[16] = {0};
		if (prctl(PR_GET_NAME, name) || strcmp(name, "OpenXrRenderLoo")) {
			return;
		}
	}
	errno = 0;
	int current = getpriority(PRIO_PROCESS, 0);
	int error = errno;
	int target = start ? state->requested : state->saved;
	if (!error && ((start && current > state->requested) || (!start && current == state->requested))) {
		if (setpriority(PRIO_PROCESS, 0, target) != 0) {
			error = errno;
		} else if (start) {
			state->saved = current;
			state->tid = tid;
		}
	}
	__android_log_print(ANDROID_LOG_INFO, "PacificM", "N %d %d %d %d %d %d", getpid(), tid,
	                    start, current, getpriority(PRIO_PROCESS, 0), error);
	if (!start && !error) {
		state->checked = false;
		state->tid = 0;
	}
}
