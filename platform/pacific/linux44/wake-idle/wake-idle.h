// SPDX-License-Identifier: GPL-2.0-only
// Lab-only HMP experiment for the foreground WebXR session. The marker
// cannot supply a PID, path, wake value, clock, priority or affinity.
#pragma once
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum wi_role { WI_XR, WI_GPU, WI_IO_GPU, WI_RENDER, WI_IO_RENDER, WI_COUNT };
static const char *const wi_names[] = {
    "OpenXrRenderLoo", "CrGpuMain", "Chrome_ChildIOT", "CrRendererMain", "Chrome_ChildIOT"
};
struct wi_task {
    int fd, pid, tid, uid, old, changed;
    char cmd[192];
};
struct wi_state {
    struct wi_task task[WI_COUNT];
    int armed, active, finished, seen;
    long long start, next;
};

static int wi_get(int dir, const char *file, char *buf, size_t size) {
    int fd = openat(dir, file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, size - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    buf[strcspn(buf, "\n")] = 0;
    return 1;
}

static int wi_number(const char *s) {
    return *s && strspn(s, "0123456789") == strlen(s) && strlen(s) <= 7;
}

static int wi_role_for(const char *cmd, const char *comm) {
    const char *sandbox = "org.chromium.chrome:sandboxed_process0:"
                          "org.chromium.content.app.SandboxedProcessService0:";
    if (!strcmp(cmd, "org.chromium.chrome")) {
        return !strcmp(comm, wi_names[WI_XR]) ? WI_XR : -1;
    }
    int start;
    if (!strcmp(cmd, "org.chromium.chrome:privileged_process0")) {
        start = WI_GPU;
    } else if (!strncmp(cmd, sandbox, strlen(sandbox))) {
        const char *p = cmd + strlen(sandbox);
        size_t n = strspn(p, "0123456789");
        if (!n || n > 7 || p[n] != '_' || !wi_number(p + n + 1)) return -1;
        start = WI_RENDER;
    } else return -1;
    if (!strcmp(comm, wi_names[start])) return start;
    return !strcmp(comm, wi_names[start+1]) ? start+1 : -1;
}

static int wi_same(const struct wi_task *t, int role) {
    char comm[64], cmd[192], status[4096];
    if (!wi_get(t->fd, "comm", comm, sizeof comm) ||
        !wi_get(t->fd, "cmdline", cmd, sizeof cmd) ||
        strcmp(cmd, t->cmd) || wi_role_for(cmd, comm) != role) return 0;
    // Read these fields via the pinned directory, never a re-opened TID.
    int fd = openat(t->fd, "status", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return 0;
    ssize_t n = read(fd, status, sizeof(status)-1);
    close(fd);
    if (n <= 0) return 0;
    status[n] = 0;
    const char *tgid = strstr(status, "\nTgid:"), *pid = strstr(status, "\nPid:");
    const char *uid = strstr(status, "\nUid:");
    int a, b, c, d;
    return tgid && pid && uid && atoi(tgid + 6) == t->pid && atoi(pid + 5) == t->tid &&
        sscanf(uid + 5, "%d%d%d%d", &a, &b, &c, &d) == 4 &&
        a == t->uid && a == b && b == c && c == d;
}

static int wi_read(int dir) {
    char value[8];
    if (!wi_get(dir, "sched_wake_up_idle", value, sizeof value)) return -1;
    return !strcmp(value, "0") ? 0 : !strcmp(value, "1") ? 1 : -1;
}

// Keep the original proc directory open for both writes. A dying task
// returns ESRCH or ENOENT. Reused numeric IDs cannot redirect restoration.
static int wi_write(int dir, int value) {
    int fd = openat(dir, "sched_wake_up_idle", O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    ssize_t n = write(fd, value ? "1\n" : "0\n", 2);
    close(fd);
    return n == 2 && wi_read(dir) == value ? 0 : -1;
}

static void wi_release(struct wi_state *s, int out, long long now) {
    for (int i = 0; i < WI_COUNT; i++) {
        struct wi_task *t = &s->task[i];
        if (t->fd < 0) continue;
        if (t->changed) {
            int before = wi_read(t->fd);
            if (before == 1) wi_write(t->fd, t->old);
            int after = wi_read(t->fd);
            struct stat st;
            int gone = after < 0 && fstatat(t->fd, "comm", &st, AT_SYMLINK_NOFOLLOW) &&
                       (errno == ESRCH || errno == ENOENT);
            dprintf(out,"wake-idle restore %lld tid=%d old=%d before=%d after=%d result=%s\n",
                    now, t->tid, t->old, before, after, after == t->old ? "ok" :
                    (gone ? "exited" : "failed"));
        }
        close(t->fd);
        t->fd = -1;
    }
    s->active = 0;
}

static int wi_collect(struct wi_state *s, const char *proc) {
    DIR *all = opendir(proc);
    if (!all) return 0;
    struct dirent *p, *q;
    int count = 0, valid = 1;
    while (valid && (p = readdir(all))) {
        if (!wi_number(p->d_name)) continue;
        int pid = atoi(p->d_name);
        char path[96], cmd[192];
        snprintf(path, sizeof path, "%d/cmdline", pid);
        if (!wi_get(dirfd(all), path, cmd, sizeof cmd) ||
            strncmp(cmd, "org.chromium.chrome", 19)) continue;
        snprintf(path, sizeof path, "%d/task", pid);
        int td = openat(dirfd(all), path, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        DIR *tasks = td < 0 ? NULL : fdopendir(td);
        if (!tasks) {
            if (td >= 0) close(td);
            continue;
        }
        while ((q = readdir(tasks))) {
            if (!wi_number(q->d_name)) continue;
            int tid = atoi(q->d_name);
            char comm[64];
            snprintf(path, sizeof path, "%d/comm", tid);
            if (!wi_get(td, path, comm, sizeof comm)) continue;
            int role = wi_role_for(cmd, comm);
            if (role < 0) continue;
            if (s->task[role].fd >= 0) { valid = 0; break; }
            // This kernel exposes the HMP file in the top-level TID
            // directory, not its task/<tid> subdirectory.
            int fd = openat(dirfd(all), q->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            if (fd < 0) { valid = 0; break; }
            struct wi_task *t = &s->task[role];
            *t = (struct wi_task){.fd=fd, .pid=pid, .tid=tid};
            strcpy(t->cmd, cmd);
            struct stat st;
            if (fstat(fd, &st)) { valid = 0; break; }
            t->uid = (int)st.st_uid;
            if ((role >= WI_RENDER ? t->uid < 90000 || t->uid >= 100000 :
                                     t->uid < 10000 || t->uid >= 20000) ||
                !wi_same(t, role) || sched_getscheduler(tid) != SCHED_OTHER ||
                (t->old = wi_read(fd)) < 0) {
                valid = 0;
                break;
            }
            count++;
        }
        closedir(tasks);
    }
    closedir(all);
    if (!valid || count != WI_COUNT) return 0;
    struct wi_task *t = s->task;
    char suffix[32];
    snprintf(suffix, sizeof suffix, ":%d_", t[WI_XR].pid);
    return t[WI_XR].uid == t[WI_GPU].uid && t[WI_GPU].pid == t[WI_IO_GPU].pid &&
           t[WI_RENDER].pid == t[WI_IO_RENDER].pid && strstr(t[WI_RENDER].cmd, suffix) != NULL;
}

static void wi_sample(struct wi_state *s, int out, long long now, const char *event) {
    for (int i=0; i<WI_COUNT; i++) {
        struct wi_task *t = &s->task[i];
        struct stat st;
        if (!strcmp(event, "start") &&
            !fstatat(t->fd, "sched_wake_up_idle", &st, AT_SYMLINK_NOFOLLOW))
            dprintf(out,"wake-idle node %lld role=%d owner=%u mode=%04o\n",
                    now, i, (unsigned)st.st_uid, (unsigned)(st.st_mode & 0777));
        char stat[128] = "?";
        wi_get(t->fd, "schedstat", stat, sizeof stat);
        dprintf(out,"wake-idle %s %lld role=%d pid=%d tid=%d uid=%d old=%d actual=%d stats=%s\n",
                event, now, i, t->pid, t->tid, t->uid, t->old, wi_read(t->fd), stat);
    }
}

static void wi_tick(struct wi_state *s, int out, long long now, int arm, const char *proc) {
    if (!arm || (s->armed && s->armed != arm) ||
        (s->armed && now - s->start >= 105000)) {
        if (s->active) {
            wi_sample(s, out, now, "end");
            wi_release(s, out, now);
        }
        if (s->armed && !s->finished) dprintf(out,"wake-idle stop %lld\n", now);
        if (!arm) *s = (struct wi_state){0};
        else s->finished = 1;
        return;
    }
    if (s->finished || now < s->next) return;
    if (!s->armed) {
        s->armed = arm;
        s->start = now;
        dprintf(out,"wake-idle arm %lld mode=%d\n",now,arm);
    }
    if (s->active) {
        int ok = 1;
        for (int i=0; i<WI_COUNT; i++) {
            struct wi_task *t = &s->task[i];
            if (!wi_same(t,i) || wi_read(t->fd) != (arm == 1 ? 1 : t->old)) ok = 0;
        }
        wi_sample(s, out, now, ok ? "sample" : "lost");
        if (!ok) {
            wi_release(s, out, now);
            s->finished = 1;
        }
        s->next = now + 2000;
        return;
    }
    for (int i=0; i<WI_COUNT; i++) s->task[i].fd = -1;
    s->next = now + 450;
    if (!wi_collect(s, proc)) {
        int mask = 0;
        for (int i=0; i<WI_COUNT; i++)
            if (s->task[i].fd >= 0) mask |= 1 << i;
        if (mask != s->seen) {
            dprintf(out,"wake-idle pending %lld mask=%d\n",now,mask);
            s->seen = mask;
        }
        wi_release(s, out, now);
        if (now - s->start >= 35000) {
            dprintf(out,"wake-idle unmatched %lld\n",now);
            s->finished = 1;
        }
        return;
    }
    for (int i=0; arm == 1 && i<WI_COUNT; i++) {
        struct wi_task *t = &s->task[i];
        int valid = wi_same(t, i) && wi_read(t->fd) == t->old;
        if (valid && !t->old) {
            t->changed = 1;
            valid = !wi_write(t->fd, 1);
        }
        if (!valid) {
            dprintf(out,"wake-idle failed %lld role=%d\n",now,i);
            wi_release(s, out, now);
            s->finished = 1;
            return;
        }
    }
    s->active = 1;
    wi_sample(s, out, now, "start");
    s->next = now + 2000;
}

static int wi_marker(const char *file) {
    struct stat st;
    return !lstat(file, &st) && S_ISREG(st.st_mode) && st.st_uid == 2000 &&
           st.st_nlink == 1 && st.st_size == 0 && !(st.st_mode & 022);
}

static void wi_control(int out, int done) {
    static struct wi_state state;
    struct timespec tm;
    int on = !done && wi_marker("/data/local/tmp/apptest/wake-idle");
    int baseline = !done && wi_marker("/data/local/tmp/apptest/wake-idle-observe");
    if (clock_gettime(CLOCK_MONOTONIC, &tm)) {
        if (state.active) wi_release(&state, out, -1);
        state.finished = 1;
        return;
    }
    wi_tick(&state, out, tm.tv_sec * 1000LL + tm.tv_nsec / 1000000,
            on == baseline ? 0 : on ? 1 : 2, "/proc");
}
