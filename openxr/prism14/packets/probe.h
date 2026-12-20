// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Diagnostic build only. Read only this process's readable shared KGSL
// mappings in an isolated disposable Android 14 guest.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

namespace prism_packets {
inline char directory[PATH_MAX]{};
inline unsigned frames = 0;

inline void arm(const char *appFiles) {
    if (appFiles && *appFiles=='/' && strlen(appFiles)<sizeof directory)
        strcpy(directory, appFiles);
}

inline bool due() {
    return *directory && frames < 12 && ++frames == 12;
}

// This exact basename must not have existed before this capture. Neither
// following links nor falling back to shared storage is acceptable.
inline int exclusiveDir(const char *parent) {
    constexpr int flags = O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC;
    int root = open(parent, flags);
    if (root < 0) return -1;
    struct stat s{};
    int fd = -1;
    if (!fstat(root, &s) && s.st_uid==getuid() && !(s.st_mode & S_IWOTH) &&
        !mkdirat(root, "prism-kgsl", 0700)) {
        fd = openat(root, "prism-kgsl", flags);
        if (fd >= 0 && (fstat(fd, &s) || s.st_uid!=getuid() || (s.st_mode & 077))) {
            close(fd);
            fd = -1;
        }
    }
    close(root);
    return fd;
}

inline bool save(int dir, const char *name, const void *bytes, size_t size) {
    int fd = openat(dir, name, O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL, 0600);
    if (fd < 0) return false;
    ssize_t n = write(fd, bytes, size);
    bool closed = close(fd)==0;
    if (n < 0 || size_t(n)!=size || !closed) {
        unlinkat(dir, name, 0);
        return false;
    }
    return true;
}

inline bool mapping(const char *line, unsigned long &address, size_t &bytes) {
    char mode[5], path[64];
    unsigned long limit;
    if (sscanf(line, "%lx-%lx %4s %*s %*s %*s %63s",
               &address, &limit, mode, path)!=4 ||
        strlen(mode)!=4 || mode[0]!='r' || mode[2]!='-' || mode[3]!='s' ||
        strcmp(path, "/dev/kgsl-3d0") || !address || limit <= address)
        return false;
    bytes = limit-address;
    return true;
}

inline bool fits(size_t bytes, size_t used, bool allowVsc) {
    return used <= (32u << 20) && bytes <= (32u << 20) - used &&
        (bytes <= (2u << 20) || (allowVsc && bytes == 4198400));
}

inline void snapshot() {
    int dir = exclusiveDir(directory);
    if (dir < 0) {
        LOG("XR_PACKET skipped, app-private directory unavailable");
        return;
    }
    FILE *maps = fopen("/proc/self/maps", "re");
    if (!maps) {
        close(dir);
        LOG("XR_PACKET no maps");
        return;
    }
    // A5xx Vulkan can allocate sixteen 256 KiB visibility streams
    // followed by a 4 KiB page of sizes in a single CPU mapping.
    bool allowVsc = PRISM_CAPTURE_VSC;
    size_t used = 0;
    unsigned files = 0, skipped = 0, failed = 0, lines = 0;
    char line[1024], name[64];
    while (lines < 32768 && fgets(line, sizeof line, maps)) {
        ++lines;
        unsigned long address;
        size_t bytes;
        if (!mapping(line, address, bytes)) continue;
        if (files + failed >= 512 || !fits(bytes, used, allowVsc)) {
            ++skipped;
            continue;
        }
        if (bytes > (2u << 20)) allowVsc = false;
        used += bytes;
        snprintf(name, sizeof name, "%lx.bin", address);
        if (save(dir, name, reinterpret_cast<const void *>(address), bytes)) ++files;
        else ++failed;
    }
    bool complete = feof(maps) && !ferror(maps) && !failed && files;
    fclose(maps);
    char report[160];
    int n = snprintf(report, sizeof report,
        "files=%u skipped=%u failed=%u attempted_bytes=%zu\n", files, skipped, failed, used);
    if (complete && n > 0 && size_t(n) < sizeof report)
        complete = save(dir, "complete.txt", report, size_t(n));
    else complete = false;
    close(dir);
    LOG("XR_PACKET complete=%d %s", int(complete), report);
}
} // namespace prism_packets
