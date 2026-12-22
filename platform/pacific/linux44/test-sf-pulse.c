// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fail, calls, active;
static int pulse_write(int dir, const char *file, const char *value) {
    assert(dir == 7);
    if (++calls == fail)
        return -1;
    if (strstr(file, "/enable")) {
        int bit = strstr(file, "switch") ? 1 : 2;
        if (value[0] == '1') {
            assert(calls > 2);
            active |= bit;
        } else {
            active &= ~bit;
        }
    } else if (strstr(file, "switch")) {
        assert(!strcmp(value, "prev_pid == 1393 || next_pid == 1393"));
    } else {
        assert(!strcmp(value, "pid == 1393"));
    }
    return 0;
}
#include "sf-pulse.h"

int main(void) {
    struct sf_pulse_state s = {.pid = 1393};
    assert(!sf_pulse_toggle(7, -1, &s, 1));
    for (int i = 1; i <= 4; ++i) {
        calls = 0;
        fail = i;
        assert(!sf_pulse_start(7, s.pid));
        assert(active == 0);
    }
    calls = fail = 0;
    assert(sf_pulse_start(7, s.pid) && active == 3);
    assert(!sf_pulse_stop(7) && active == 0);
    const char *data =
        "cpu [003] ...1 18.500000: cpu_frequency: state=307200 cpu_id=2\n"
        "peer-582 [001] ...2 18.510000: sched_wakeup: comm=surfaceflinger pid=1393 prio=118 target_cpu=002\n"
        "other-801 [002] ...1 18.511000: sched_switch: prev_comm=other prev_pid=801 prev_prio=117 prev_state=S ==> next_comm=surfaceflinger next_pid=1393 next_prio=118\n"
        "sf-1393 [002] ...2 18.512000: sched_switch: prev_comm=sf prev_pid=1393 prev_prio=118 prev_state=R+ ==> next_comm=other next_pid=801 next_prio=92\n";
    const char *expected =
        "cpu [003] ...1 18.500000: cpu_frequency: state=307200 cpu_id=2\n"
        "SL 18.510000 1 W - 118 -1\n"
        "SL 18.511000 2 I - 118 117\n"
        "SL 18.512000 2 O R 118 92\n";
    for (size_t i = 0; i <= strlen(data); ++i) {
        char out[1024] = {0};
        int first = sf_pulse_filter(&s, data, i, out, sizeof(out));
        assert(first >= 0);
        int second = sf_pulse_filter(&s, data + i, strlen(data)-i, out+first, sizeof(out)-first);
        assert(second >= 0);
        assert(!strcmp(out, expected));
    }
    char out[256];
    assert(sf_pulse_record("x-1 [001] ...1 33.2: sched_wakeup: pid=1394 prio=98", 1393, out, sizeof(out))<0);
    return 0;
}
