// SPDX-License-Identifier: GPL-2.0-only
// Diagnostic only. Require both exact trace filters before enabling either.
#if TEST_PACIFIC_SF_KGSL
#include "kgsl-compact.h"
#endif
struct sf_pulse_state {
    int armed, pid, running;
    char row[4096];
    size_t used;
};

static int sf_pulse_pid(void) {
    DIR *dir = opendir("/proc");
    if (!dir)
        return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(dir))) {
        const char *s = e->d_name;
        if (*s < '1' || *s > '9' || strlen(s) > 8 || strspn(s, "0123456789") != strlen(s))
            continue;
        int pid = atoi(s);
        char path[64], buf[96];
        snprintf(path, sizeof(path), "/proc/%d/cmdline", pid);
        int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            continue;
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        close(fd);
        if (n <= 0)
            continue;
        buf[n] = 0;
        if (strcmp(buf, "/system/bin/surfaceflinger"))
            continue;
        // Pulse runs outside the private Android mount namespace.
        // Verify the actual UID instead of resolving guest paths here.
        snprintf(path, sizeof(path), "/proc/%d/status", pid);
        fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0)
            continue;
        char status[1024];
        n = read(fd, status, sizeof(status) - 1);
        close(fd);
        if (n < 1)
            continue;
        status[n] = 0;
        const char *user = strstr(status, "\nUid:");
        int uid, effective;
        if (!user || sscanf(user, " Uid: %d %d", &uid, &effective) != 2 ||
            uid != 1000 || effective != 1000)
            continue;
        if (found) {
            found = 0;
            break;
        }
        found = pid;
    }
    closedir(dir);
    return found;
}

static int sf_pulse_stop(int dir) {
    int a = pulse_write(dir, "events/sched/sched_switch/enable", "0");
    int b = pulse_write(dir, "events/sched/sched_wakeup/enable", "0");
    return a || b;
}

static int sf_pulse_start(int dir, int pid) {
    char sw[96], wk[48];
    if (pid < 1 || pid > 99999999)
        return 0;
    snprintf(sw, sizeof(sw), "prev_pid == %d || next_pid == %d", pid, pid);
    snprintf(wk, sizeof(wk), "pid == %d", pid);
    if (pulse_write(dir, "events/sched/sched_switch/filter", sw) ||
        pulse_write(dir, "events/sched/sched_wakeup/filter", wk) ||
        pulse_write(dir, "events/sched/sched_switch/enable", "1") ||
        pulse_write(dir, "events/sched/sched_wakeup/enable", "1")) {
        sf_pulse_stop(dir);
        return 0;
    }
    return 1;
}

// Use the existing benchmark marker, never open a shell-supplied filename.
static int sf_pulse_toggle(int dir, int out, struct sf_pulse_state *s, int gpu) {
#if TEST_PACIFIC_SF_KGSL
    int wanted = gpu;
#else
    int wanted = !gpu && access("/data/local/tmp/apptest/warp-deadline-enabled", F_OK) == 0;
#endif
    if (wanted && !s->armed) {
        s->armed = 1;
        int pid = sf_pulse_pid();
        if (sf_pulse_start(dir, pid)) {
            s->pid = pid;
            s->running = 1;
            dprintf(out, "sf=%d\n", pid);
        } else {
            dprintf(out, "sf=unavailable pid=%d\n", pid);
        }
    } else if (!wanted && s->running) {
        s->running = 0;
        if (sf_pulse_stop(dir))
            return -1;
        dprintf(out, "sf=stop\n");
    }
    return 0;
}

// Keep timestamps, scheduling state and numeric priorities only. Never
// include the names or arguments of unrelated processes in SF records.
static int sf_pulse_record(const char *line, int pid, char *out, size_t size) {
    const char *end = strstr(line, ": sched_switch: ");
    int sw = end != NULL;
    if (!end)
        end = strstr(line, ": sched_wakeup: ");
    if (!end) {
#if TEST_PACIFIC_SF_KGSL
        return kgsl_compact_row(line, out, size);
#else
        return 0;
#endif
    }
    const char *from = end;
    while (from > line && ((from[-1] >= '0' && from[-1] <= '9') || from[-1] == '.'))
        --from;
    const char *br = from;
    while (br > line && *br != '[')
        --br;
    if (from == end || end - from > 24 || from - br < 5 || memcmp(br, "[00", 3) ||
        br[3] < '0' || br[3] > '3' || br[4] != ']')
        return -1;

    int prio, peer = -1;
    char kind = 'W', state = '-';
    if (sw) {
        const char *a = strstr(end, " prev_pid=");
        const char *b = strstr(end, " next_pid=");
        int prev, next, pp, np;
        if (!a || !b || sscanf(a, " prev_pid=%d prev_prio=%d prev_state=%c", &prev, &pp, &state) != 3 ||
            sscanf(b, " next_pid=%d next_prio=%d", &next, &np) != 2 ||
            (prev != pid && next != pid))
            return -1;
        kind = prev == pid ? 'O' : 'I';
        prio = prev == pid ? pp : np;
        peer = prev == pid ? np : pp;
        if (kind == 'I')
            state = '-';
    } else {
        const char *p = strstr(end, " pid=");
        int id;
        if (!p || sscanf(p, " pid=%d prio=%d", &id, &prio) != 2 || id != pid)
            return -1;
    }

    int n = snprintf(out, size, "SL %.*s %c %c %c %d %d\n", (int)(end-from), from, br[3],
                     kind, state, prio, peer);
    return n > 0 && (size_t)n < size ? n : -1;
}

static int sf_pulse_filter(struct sf_pulse_state *s, const char *buf, size_t count,
                           char *out, size_t size) {
    size_t total = 0;
    for (size_t i = 0; i < count; ++i) {
        if (s->used + 1 >= sizeof(s->row))
            return -1;
        s->row[s->used++] = buf[i];
        if (buf[i] != '\n')
            continue;
        s->row[s->used] = 0;
        int n = sf_pulse_record(s->row, s->pid, out + total, size - total);
#if TEST_PACIFIC_SF_KGSL
        // Unknown event types are discarded. No raw task names go to shell.
        if (n == -1 || n == 0)
            return -1;
        if (n > 0)
            total += (size_t)n;
#else
        if (n < 0)
            return -1;
        if (!n) {
            if (s->used > size - total)
                return -1;
            memcpy(out + total, s->row, s->used);
            total += s->used;
        } else {
            total += (size_t)n;
        }
#endif
        s->used = 0;
    }
    return (int)total;
}
