// SPDX-License-Identifier: GPL-3.0-only
#include <cassert>
#define LOG(...) ((void)0)
#define PRISM_CAPTURE_VSC 0
#include "probe.h"

int main(int argc, char **argv) {
    using namespace prism_packets;
    assert(argc==2);
    unsigned long address = 0;
    size_t bytes = 0;
    assert(mapping("1000-2000 rw-s 0 00:00 1 /dev/kgsl-3d0", address, bytes));
    assert(address==4096 && bytes==4096);
    assert(!mapping("1000-2000 rw-p 0 00:00 1 /dev/kgsl-3d0", address, bytes));
    assert(!mapping("1000-2000 rw-s 0 00:00 1 /dev/kgsl-3d01", address, bytes));
    assert(!mapping("1000-2000 r-xs 0 00:00 1 /dev/kgsl-3d0", address, bytes));
    assert(!mapping("2000-1000 r--s 0 00:00 1 /dev/kgsl-3d0", address, bytes));
    assert(fits(2u<<20, 30u<<20, false));
    assert(!fits(2u<<20, 31u<<20, true));
    assert(!fits(4198400, 0, false));
    assert(!fits(4198401, 0, true));
    assert(fits(4198400, 0, true));
    assert(!fits(4198400, 28u<<20, true));
    assert(!due());
    arm(argv[1]);
    for (int i = 1; i <= 30; ++i) assert(due()==(i==12));
    int dir = exclusiveDir(directory);
    assert(dir >= 0);
    assert(exclusiveDir(directory) < 0);
    assert(save(dir, "first", "keep", 4));
    assert(!save(dir, "first", "edit", 4));
    assert(!symlinkat("first", dir, "other"));
    assert(!save(dir, "other", "edit", 4));
    int fd = openat(dir, "first", O_RDONLY);
    assert(fd >= 0);
    char value[4];
    assert(read(fd, value, 4)==4 && !memcmp(value, "keep", 4));
    struct stat s{};
    assert(!fstat(fd, &s) && !(s.st_mode & 077));
    close(fd);
    close(dir);
}
