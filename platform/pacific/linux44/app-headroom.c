// SPDX-License-Identifier: GPL-2.0-only
// Private RAM lab only. Test spare resident memory after timing is complete.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/magic.h>
#include <signal.h>
#include <sys/vfs.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

enum {
    PAGE_BYTES = 4096,
    BLOCK_BYTES = 8 * 1024 * 1024,
    TOTAL_BYTES = 200 * 1024 * 1024,
    RESERVE_KIB = 32 * 1024,
    BLOCKS = TOTAL_BYTES / BLOCK_BYTES,
    PAGES = TOTAL_BYTES / PAGE_BYTES
};
static unsigned char residency[PAGES];
struct counters {
    int64_t time;
    long avail, free, cma, anon, shmem, swap, direct, compact, in, out;
};

static int64_t us(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) _exit(9);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static int proc(const char *path, char *text, size_t cap) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    size_t n = 0;
    while (n + 1 < cap) {
        ssize_t k = read(fd, text + n, cap - n - 1);
        if (k < 0 && errno == EINTR) continue;
        if (k < 0) { close(fd); return -1; }
        if (!k) { text[n] = 0; close(fd); return 0; }
        n += k;
    }
    close(fd);
    return -1;
}

static long value(char *text, const char *name) {
    size_t n = strlen(name);
    for (char *line = text; line && *line;) {
        if (!strncmp(line, name, n) && (line[n] == ' ' || line[n] == ':')) {
            char *end;
            long v = strtol(line + n + 1, &end, 10);
            return end == line + n + 1 ? -1 : v;
        }
        line = strchr(line, '\n');
        if (line) ++line;
    }
    return -1;
}

static int snapshot(struct counters *s) {
    s->time = us();
    static char text[32768];
    if (proc("/proc/meminfo", text, sizeof(text))) return -1;
    s->avail = value(text, "MemAvailable");
    s->free = value(text, "MemFree");
    s->cma = value(text, "CmaFree");
    s->anon = value(text, "AnonPages");
    s->shmem = value(text, "Shmem");
    s->swap = value(text, "SwapTotal");
    if (proc("/proc/vmstat", text, sizeof(text))) return -1;
    s->direct = value(text, "allocstall");
    s->compact = value(text, "compact_stall");
    s->in = value(text, "pswpin");
    s->out = value(text, "pswpout");
    return (s->avail < 0 || s->free < 0 || s->cma < 0 || s->shmem < 0 || s->anon < 0 || s->swap < 0 ||
            s->direct < 0 || s->compact < 0 || s->in < 0 || s->out < 0) ? -1 : 0;
}
static int room(const struct counters *s, unsigned needed) {
    return !s->swap && s->avail >= 1024 * 1024L &&
           s->free - s->cma >= (long)(needed / 1024) + RESERVE_KIB;
}
static int stalled(const struct counters *now, const struct counters *start) {
    return now->direct != start->direct || now->compact != start->compact ||
           now->in != start->in || now->out != start->out;
}
static void show(const char *name, const struct counters *s) {
    printf("HEADROOM %s uptime_us=%" PRId64 " available_kib=%ld free_kib=%ld cma_kib=%ld "
           "anon_kib=%ld shmem_kib=%ld allocstall=%ld compact_stall=%ld pswpin=%ld pswpout=%ld\n",
           name, s->time, s->avail, s->free, s->cma, s->anon, s->shmem, s->direct, s->compact,
           s->in, s->out);
}
static uint64_t mark(size_t i) { return ((uint64_t)i + 1) * UINT64_C(1000000007); }

int main(int argc, char **argv) {
    struct utsname kernel;
    struct statfs fs;
    int shared = argc == 2 && !strcmp(argv[1], "--shared-200-mib");
    if (argc != 2 || (!shared && strcmp(argv[1], "--touch-200-mib")) || getuid()!=2000 ||
        geteuid()!=2000 || uname(&kernel) || strcmp(kernel.release, "4.4.302-pacific") ||
        statfs("/data", &fs) || fs.f_type != TMPFS_MAGIC ||
        sysconf(_SC_PAGESIZE)!=PAGE_BYTES || us() >= INT64_C(288000000)) return 2;
    signal(SIGALRM, SIG_DFL);
    alarm(4);
    setvbuf(stdout, NULL, _IONBF, 0);
    struct counters before, during, after;
    if (snapshot(&before)) return 3;
    printf("HEADROOM mapping=%s\n", shared ? "shared" : "private");
    show("before", &before);
    if (before.anon < 150 * 1024L || !room(&before, TOTAL_BYTES)) {
        puts("HEADROOM SKIP reserve or swap check");
        return 4;
    }
    void *base = mmap(NULL, TOTAL_BYTES, PROT_READ|PROT_WRITE,
                      (shared ? MAP_SHARED : MAP_PRIVATE) | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return 5;
    memset(residency, 0, sizeof(residency));
    struct rusage start, stop;
    if (getrusage(RUSAGE_SELF, &start)) return 6;
    volatile uint64_t *p = base;
    size_t touched = 0;
    int64_t worst = 0, sum = 0, t0 = us();
    const char *reason = NULL;
    for (unsigned b = 0; b < BLOCKS; ++b) {
        if (snapshot(&during)) { reason = "counters"; break; }
        if (!room(&during, BLOCK_BYTES) || stalled(&during, &before)) {
            reason = "pressure"; break;
        }
        int64_t begin = us();
        if (begin - t0 > 3000000) { reason = "deadline"; break; }
        size_t last = touched + BLOCK_BYTES / PAGE_BYTES;
        for (; touched < last; ++touched)
            p[touched * (PAGE_BYTES / sizeof(*p))] = mark(touched);
        int64_t elapsed = us() - begin;
        if (elapsed > worst) worst = elapsed;
        sum += elapsed;
    }
    size_t resident = 0;
    if (!reason && mincore(base, TOTAL_BYTES, residency)) reason = "mincore";
    if (!reason) {
        for (size_t i = 0; i < touched; ++i) {
            resident += residency[i] & 1;
            if (p[i * (PAGE_BYTES / sizeof(*p))] != mark(i)) {
                reason = "readback"; break;
            }
        }
        if (resident != PAGES) reason = "missing pages";
    }
    if (snapshot(&during) || getrusage(RUSAGE_SELF, &stop)) return 6;
    int64_t held = us() - t0;
    if (munmap(base, TOTAL_BYTES) || snapshot(&after)) return 7;
    if (!reason && (stalled(&after, &before) || !room(&during, 0))) reason = "pressure";
    show("resident", &during);
    show("released", &after);
    printf("HEADROOM %s pages=%zu resident=%zu total_us=%" PRId64
           " touch_us=%" PRId64 " worst_8mib_us=%" PRId64 " minflt=%ld majflt=%ld\n",
           reason ? reason : "PASS", touched, resident, held, sum, worst,
           stop.ru_minflt - start.ru_minflt, stop.ru_majflt - start.ru_majflt);
    return reason ? 8 : 0;
}
