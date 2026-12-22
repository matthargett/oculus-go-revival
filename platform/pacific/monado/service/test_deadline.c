// SPDX-License-Identifier: MIT
// Host test. Stub file operations so the test never touches the device.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "pacific_phase.h"

struct pacific_frame
{
	int64_t id, source, submit, done, gpu;
	int mode, layers, warp, ok;
};

static int64_t now;
static const char *gate;
static unsigned opens, writes, clears, closes;
static int open_error, write_error;
static char message[80];

static int
mock_open(const char *path, int flags)
{
	assert((flags & (O_CLOEXEC | O_NOFOLLOW)) == (O_CLOEXEC | O_NOFOLLOW));
	if (strcmp(path, "/data/local/tmp/apptest/warp-deadline-enabled") == 0) {
		assert((flags & O_ACCMODE) == O_RDONLY);
		return gate ? 8 : -1;
	}
	assert(strcmp(path, "/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline") == 0);
	assert((flags & O_ACCMODE) == O_WRONLY);
	++opens;
	errno = open_error;
	return open_error ? -1 : 9;
}

static ssize_t
mock_read(int fd, char *buf, size_t size)
{
	assert(fd == 8 && gate);
	size_t len = strlen(gate);
	if (len > size) {
		len = size;
	}
	memcpy(buf, gate, len);
	return (ssize_t)len;
}

static int
mock_close(int fd)
{
	assert(fd == 8 || fd == 9);
	closes += fd == 9;
	return 0;
}

static ssize_t
mock_pwrite(int fd, const char *buf, size_t size, off_t offset)
{
	assert(fd == 9 && offset == 0 && size < sizeof(message));
	memcpy(message, buf, size);
	message[size] = '\0';
	if (!strcmp(message, "0 0 0\n")) {
		++clears;
	} else if (write_error) {
		errno = write_error;
		return -1;
	} else {
		++writes;
		now += 5000;
	}
	return (ssize_t)size;
}

#define os_monotonic_get_ns() now_for_test()
static int64_t
now_for_test(void)
{
	return now;
}

#define PACIFIC_LOG(...) ((void)snprintf(NULL, 0, __VA_ARGS__))
#define open mock_open
#define read mock_read
#define close mock_close
#define pwrite mock_pwrite
#include "pacific_deadline.h"

int
main(void)
{
	struct pacific_deadline d = {.fd = -1};
	struct pacific_clock c = {.anchor = 100000000, .wake = 120050000, .period = 13900000,
	                          .source = 1, .locked = true};
	struct pacific_frame f = {.id = 1, .mode = 6, .warp = 1, .layers = 1, .source = 90000000,
	                          .submit = 121000000, .done = 127000000, .gpu = 5500000, .ok = 1};
	now = f.submit;
	assert(pacific_deadline_edge(&c, now) == 127800000);
	assert(!pacific_deadline_edge(&c, 120000000)); // Before wake.
	assert(!pacific_deadline_edge(&c, 127800000)); // Reached target.
	assert(!pacific_deadline_edge(&c, 128000000)); // No rollover to next scan.
	assert(!pacific_deadline_edge(&c, 151000000)); // Stale wake.
	c.source = 0;
	assert(!pacific_deadline_edge(&c, now));
	c.source = 2;
	c.period = 16666667;
	assert(!pacific_deadline_edge(&c, now));
	c.period = 13900000;
	c.locked = false;
	assert(!pacific_deadline_edge(&c, now));
	c.locked = true;
	struct pacific_clock stale = c;
	stale.wake += 200000000;
	assert(!pacific_deadline_edge(&stale, now + 200000000));
	assert(!pacific_deadline_enabled());
	gate = "1\nmore";
	assert(!pacific_deadline_enabled());
	gate = "0\n";
	pacific_deadline_submit(&d, &c, &f);
	assert(!opens);
	gate = "1\n";
	pacific_deadline_submit(&d, &c, &f);
	assert(!opens); // Gate is sampled at most once a second in continuous operation.
	d.recheck = 0;
	pacific_deadline_submit(&d, &c, &f);
	assert(!strcmp(message, "127800000 0 13900000\n"));
	assert(opens == 1 && writes == 1 && d.sent == 1 && d.cost == 5000);
	pacific_deadline_complete(&d, &f);
	c.wake += c.period;
	now = f.submit + c.period;
	pacific_deadline_submit(&d, &c, &f);
	assert(!strcmp(message, "141700000 5500000 13900000\n"));
	assert(opens == 1 && writes == 2 && d.sent == 2);
	f.gpu = 6000001;
	pacific_deadline_complete(&d, &f);
	assert(!d.gpu); // Discard invalid duration; never use queue delay as GPU work.
	f.gpu = 5500000;
	f.ok = 0;
	pacific_deadline_complete(&d, &f);
	assert(!d.gpu);
	f.ok = 1;
	pacific_deadline_complete(&d, &f);
	c.wake += c.period * 3;
	now = f.submit + c.period * 4;
	pacific_deadline_submit(&d, &c, &f);
	assert(!strcmp(message, "183400000 0 13900000\n")); // GPU sample expired.
	write_error = ERANGE;
	pacific_deadline_submit(&d, &c, &f);
	assert(d.missed == 1 && !d.errors && !d.reopen);
	write_error = 0;
	now = 183400001;
	pacific_deadline_submit(&d, &c, &f);
	assert(d.missed == 2 && writes == 3);
	c.wake += c.period;
	now = f.submit + c.period * 5;
	pacific_deadline_submit(&d, &c, &f);
	assert(writes == 4 && opens == 1);
	f.layers = 0;
	pacific_deadline_submit(&d, &c, &f);
	assert(clears == 1 && closes == 1 && !d.active && d.fd == -1);
	f.layers = 1;
	open_error = ENOENT;
	pacific_deadline_submit(&d, &c, &f);
	open_error = 0;
	pacific_deadline_submit(&d, &c, &f);
	assert(opens == 2 && d.errors == 1 && d.fd == -1 && d.reopen > now);
	d.reopen = 0;
	pacific_deadline_submit(&d, &c, &f);
	assert(opens == 3 && writes == 5);
	d.recheck = 0;
	gate = NULL;
	pacific_deadline_submit(&d, &c, &f);
	assert(!d.active && clears == 2 && closes == 2);
	pacific_deadline_stop(&d);
	assert(clears == 2 && closes == 2);
	return 0;
}
