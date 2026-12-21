#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the lab's cgroup setup block against host-only fake syscalls."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
PRE = r"""
#include <assert.h>
#include <string.h>
#define ROOT "/mnt/fw"
#define CG ROOT "/sys/fs/cgroup"
#define MS_REMOUNT 1
#define MS_BIND 2
#define MS_NODEV 4
#define MS_NOSUID 8
#define MS_NOEXEC 16
#define MS_RDONLY 32
#define check(ok) do { if (!(ok)) return 0; } while (0)
#define logmsg(...) ((void)0)
static int count, fail;
static int step(void) { return ++count == fail ? -1 : 0; }
static int mount(const char *src, const char *dst, const char *fs, int flags, void *data) {
    assert(!src && !fs && !data && !strcmp(dst, CG));
    assert(flags == (MS_REMOUNT|MS_BIND|MS_NODEV|MS_NOSUID|MS_NOEXEC|
                     (TEST_ACTIVITIES ? 0 : MS_RDONLY)));
    return step();
}
#if TEST_ACTIVITIES
struct statfs { unsigned long f_type; };
struct stat { int st_uid, st_gid, st_mode; };
#define S_ISDIR(mode) (((mode)&040000) != 0)
static int statfs(const char *p, struct statfs *s) {
    assert(!strcmp(p, CG));
    s->f_type = fail == -1 ? 0 : 0x63677270UL;
    return step();
}
static int stat(const char *p, struct stat *s) {
    assert(!strcmp(p, CG));
    s->st_uid = fail == -2 ? 0 : 1000;
    s->st_gid = 1000;
    s->st_mode = fail == -3 ? 0644 : 040775;
    return step();
}
static int chown(const char *p, int uid, int gid) {
    assert(!strcmp(p, count == 3 ? CG : CG "/cgroup.procs"));
    assert(uid == 1000 && gid == 1000);
    return step();
}
static int chmod(const char *p, int mode) {
    assert(!strcmp(p, count == 4 ? CG : CG "/cgroup.procs"));
    assert(mode == (count == 4 ? 0775 : 0664));
    return step();
}
#endif
static int setup(int error) {
    count = 0;
    fail = error;
"""
POST = r"""
    return 1;
}
int main(void) {
    int steps = TEST_ACTIVITIES ? 8 : 1;
    assert(setup(0) && count == steps);
    for (int n = 1; n <= steps; n++) assert(!setup(n) && count == n);
    if (TEST_ACTIVITIES) {
        assert(!setup(-1) && count == 1);
        assert(!setup(-2) && count == 8);
        assert(!setup(-3) && count == 3);
    }
}
"""


class Cgroups(unittest.TestCase):
    def run_block(self, activities):
        source = (HERE / 'framework-loop.c').read_text()
        block = source.split('bind_root("/sys/fs/cgroup");\n', 1)[1].split('#endif', 1)[0]
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory) / 'test'
            subprocess.run([*shlex.split(os.getenv('CC', 'cc')), '-std=c11', '-Wall',
                            '-Wextra', '-Werror', '-DTEST_ACTIVITIES=' + str(activities),
                            '-x', 'c', '-', '-o', out], check=True, text=True,
                           input=PRE + block + '#endif\n' + POST)
            subprocess.run([out], check=True)

    def test_activities(self):
        self.run_block(1)

    def test_services_only(self):
        self.run_block(0)


if __name__ == '__main__':
    unittest.main()
