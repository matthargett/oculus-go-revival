// SPDX-License-Identifier: MIT
// Where the PACIFIC_SIM mode comes from: the mode file or the property
// debug.pacific.sim, with one meaning. One of the two is chosen at service
// start and is the only one read after that. Apart from pacific_sim.cpp so
// that sim-host/mode_check.cpp can run and time these reads without Monado.
// See SIM.md.
#pragma once
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#else
#include <cstdlib>
#endif

namespace pacific_sim_mode {
enum Source { FROM_FILE = 0, FROM_PROPERTY = 1 };
constexpr const char *sourceName[2] = {"file", "property"};
// The lab's place for a switch on a guest without setprop, as ipc-mode and
// warp-deadline-enabled (pacific_ipc.h, pacific_deadline.h).
constexpr char deviceFile[] = "/data/local/tmp/apptest/sim-mode";

// One to four decimal digits, 0 to 1023: ten bits, of which pacific_sim.cpp
// gives a meaning to six. Anything else is -1.
constexpr int top = 1023;
inline int parse(const char *v, long n) {
    if (n < 1 || n > 4) return -1;
    int value = 0;
    for (long i = 0; i < n; ++i) {
        if (v[i] < '0' || v[i] > '9') return -1;
        value = 10 * value + v[i] - '0';
    }
    return value <= top ? value : -1;
}

// At most 15 bytes and one optional trailing newline. Three system calls, no
// stdio and no allocation: the caller can be the compositor's head-pose call.
// A missing, empty, longer, non-numeric, out-of-range or unreadable file, a
// directory and a symbolic link are all -1. *why says which: 0 for a value,
// the errno of open or read, -1 for content that is not 0 to 1023.
inline int fromFile(const char *path, int *why = nullptr) {
    char v[16];
    int value = -1, reason = -1;
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        reason = errno;
    } else {
        ssize_t n = read(fd, v, 15);
        if (n < 0) reason = errno;
        close(fd);
        if (n > 0 && v[n - 1] == '\n') --n;
        if (n >= 0 && (value = parse(v, n)) >= 0) reason = 0;
    }
    if (why) *why = reason;
    return value;
}

inline int fromProperty() {
#ifdef __ANDROID__
    char v[PROP_VALUE_MAX] = {0};
    return parse(v, __system_property_get("debug.pacific.sim", v));
#else
    // The host has no property service. The host check names a file to stand
    // in for the property, which a separate service process can follow.
    const char *name = getenv("PACIFIC_SIM_PROPERTY");
    return name ? fromFile(name) : -1;
#endif
}

inline int from(int source, const char *file) { return source == FROM_FILE ? fromFile(file) : fromProperty(); }

// What atStart found: a mode and the source that gave it, in one integer.
// The source sits above the ten bits of the mode.
inline int pack(int source, int mode) { return source << 10 | mode; }
inline int modeOf(int packed) { return packed & top; }
inline int sourceOf(int packed) { return packed >> 10 & 1; }

// At service start the file wins when both are valid. -1 when neither is,
// and then the driver stays as in an ordinary build.
inline int atStart(const char *file, int *fileWhy = nullptr, bool *propertyValid = nullptr) {
    const int f = fromFile(file, fileWhy), p = fromProperty();
    if (propertyValid) *propertyValid = p >= 0;
    return f >= 0 ? pack(FROM_FILE, f) : p >= 0 ? pack(FROM_PROPERTY, p) : -1;
}

// One poll while running. Only the source that gave the mode at start is
// read: its value when it is valid now, the held value when it is not. The
// other source is not read, whatever it holds. So a source that goes away
// turns nothing off, and a file that is empty or missing for a moment, as in
// the middle of a rewrite, never shows the property's value.
inline int next(const char *file, int source, int held) {
    const int mode = from(source, file);
    return mode >= 0 ? mode : held;
}
} // namespace pacific_sim_mode
