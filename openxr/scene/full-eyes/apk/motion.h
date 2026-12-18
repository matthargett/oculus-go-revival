// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "preview.h"
#include <errno.h>
#include <sys/stat.h>
#include <time.h>

namespace prism::full {
// The independent compositor client runs as shell and consumes a complete
// frame before allowing the renderer to advance. Require a fresh directory.
inline bool exchangeMotion(int dir, const char *mode, uint32_t index,
                           const uint32_t *pixels, bool reverse) {
    char tmp[64], frame[64], ack[64];
    snprintf(tmp, sizeof(tmp), ".%s-%u.tmp", mode, index);
    snprintf(frame, sizeof(frame), "%s-%u.ppm", mode, index);
    snprintf(ack, sizeof(ack), "%s-%u.ok", mode, index);
    struct stat st;
    const char *names[] = {frame, ack};
    for (const char *name : names) {
        if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT) {
            fprintf(stderr, "MOTION stale or inaccessible %s\n", name);
            return false;
        }
    }
    int fd = openat(dir, tmp, O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW, 0600);
    if (fd < 0) { perror("MOTION open"); return false; }
    if (!writePreview(fd, pixels, reverse) || renameat(dir, tmp, dir, frame)) {
        perror("MOTION publish");
        unlinkat(dir, tmp, 0);
        return false;
    }
    timespec start;
    if (clock_gettime(CLOCK_MONOTONIC, &start)) return false;
    fprintf(stderr, "MOTION posted %s time=%us\n", frame, index == 1 ? 1 : 0);
    for (;;) {
        timespec now;
        if (clock_gettime(CLOCK_MONOTONIC, &now)) return false;
        long elapsed = (now.tv_sec - start.tv_sec) * 1000000000L + now.tv_nsec - start.tv_nsec;
        if (elapsed >= 12000000000L) {
            fprintf(stderr, "MOTION timeout %s\n", ack);
            return false;
        }
        if (!fstatat(dir, ack, &st, AT_SYMLINK_NOFOLLOW)) {
            if (!S_ISREG(st.st_mode)) return false;
            fprintf(stderr, "MOTION received %s wait_ms=%.3f\n", ack, elapsed / 1e6);
            return true;
        }
        if (errno != ENOENT) { perror("MOTION ack"); return false; }
        const long remaining = 12000000000L - elapsed;
        const timespec pause = {0, remaining < 5000000L ? remaining : 5000000L};
        if (nanosleep(&pause, nullptr) && errno != EINTR) return false;
    }
}

inline bool publishMotion(const char *mode, uint32_t index,
                          const uint32_t *pixels, bool reverse) {
    int dir = open("/data/local/tmp/motion", O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    if (dir < 0) { perror("MOTION directory"); return false; }
    bool ok = exchangeMotion(dir, mode, index, pixels, reverse);
    close(dir);
    return ok;
}
} // namespace prism::full
