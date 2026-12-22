# SPDX-License-Identifier: GPL-2.0-only
"""Host checks for the optional warp node. No root, mounts, or Android tree."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest

HERE = Path(__file__).resolve().parent

FIXTURE = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#define ROOT "/mnt/fw"
#define NODE "/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline"
#define REAL "/sys/devices/platform/kgsl/warp_deadline"
#define APP "org.freedesktop.monado.openxr_runtime"
#define ROW APP " 10123 0 /data/user/0/" APP " default 3003 1\n"

static FILE *packages;
static int read_error;
static uid_t owner = 1000, assigned;
static mode_t mode = S_IFREG | 0640, node_mode = S_IFREG | 0644;
static int present, bootdev, mismatched, forks, writes, mounts, fail_remount, undos;
static jmp_buf child;

static void rows(const char *text)
{
    if (packages) fclose(packages);
    packages = tmpfile();
    assert(packages && fputs(text, packages) >= 0 && fflush(packages) == 0);
}
static int list_open(const char *path, int flags)
{
    assert(!strcmp(path, "/data/system/packages.list"));
    assert(flags == (O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
    if (!packages) return -1;
    rewind(packages);
    return dup(fileno(packages));
}
static int list_stat(int fd, struct stat *st)
{
    assert(fd >= 0);
    st->st_uid = owner;
    st->st_mode = mode;
    return 0;
}
static int device_access(const char *path, int flags)
{
    assert(!strcmp(path, "/dev/block/bootdevice") && flags == F_OK);
    errno = ENOENT;
    return bootdev ? 0 : -1;
}
static int node_stat(const char *path, struct stat *st)
{
    assert(!strcmp(path, NODE) || !strcmp(path, REAL) || !strcmp(path, ROOT REAL));
    if (!present) return -1;
    memset(st, 0, sizeof *st);
    st->st_mode = node_mode;
    st->st_ino = 15 + (mismatched && !strcmp(path, ROOT REAL));
    return 0;
}
static int device_name(struct utsname *u)
{
    strcpy(u->release, "4.4.302-pacific");
    return 0;
}
static char *node_path(const char *s, char *p)
{
    assert(!strcmp(s, NODE));
    return present ? strcpy(p, REAL) : NULL;
}
static int assign_node(const char *path, uid_t uid, gid_t gid)
{
    assert(!strcmp(path, NODE) && !gid);
    assigned = uid;
    writes++;
    return 0;
}
enum { MS_BIND=1, MS_REMOUNT=2, MS_NODEV=4, MS_NOSUID=8, MS_NOEXEC=16 };
static int bind_node(const char *src, const char *dest, const char *type,
                     int flags, const void *data)
{
    assert(!strcmp(dest, ROOT REAL) && !type && !data);
    mounts++;
    if (src) {
        assert(!strcmp(src, REAL) && flags == MS_BIND);
        return 0;
    }
    assert(flags == (MS_REMOUNT|MS_BIND|MS_NODEV|MS_NOSUID|MS_NOEXEC));
    return fail_remount ? -1 : 0;
}
static int undo_node(const char *path)
{
    assert(!strcmp(path, ROOT REAL));
    undos++;
    return 0;
}
#define open list_open
#undef ferror
#define ferror(stream) (read_error || ferror(stream))
#undef fstat
#define fstat list_stat
#define access device_access
#undef lstat
#define lstat node_stat
#define uname device_name
#define getuid() 0
#define realpath node_path
#define fork() (forks++, 0)
#define usleep(us) assert((us) == 250000)
#define lchown assign_node
#define _exit(rc) longjmp(child, 1 + (rc))
#define mount bind_node
#define umount undo_node
#define logmsg(...) ((void)0)
#define check(expr) assert(expr)
#include "warp-access.h"

static void test_uid(void)
{
    assert(warp_service_uid() == 0);
    rows("other 10100 0\n" APP ".test 10111 0\n");
    assert(warp_service_uid() == 0);
    rows("other 10100 0\n" ROW "another 10101 0\n");
    assert(warp_service_uid() == 10123);
    owner = 2000;
    assert(warp_service_uid() == 0);
    owner = 1000;
    mode = S_IFREG | 0666;
    assert(warp_service_uid() == 0);
    mode = S_IFDIR | 0755;
    assert(warp_service_uid() == 0);
    mode = S_IFREG | 0640;
    rows(APP " 10000 0\n");
    assert(warp_service_uid() == 10000);
    rows(APP " 19999 0\n");
    assert(warp_service_uid() == 19999);
    rows(APP " 9999 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " 20000 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " 10000x 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " 1x000 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " +10123 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " 010123 0\n");
    assert(warp_service_uid() == 0);
    rows(APP " 4294977296 0\n");
    assert(warp_service_uid() == 0);
    rows(ROW APP " 10124 0\n");
    assert(warp_service_uid() == 0);
    rows(ROW ROW);
    assert(warp_service_uid() == 0);
    rows(APP "\n" ROW);
    assert(warp_service_uid() == 0);
    rows(ROW);
    read_error = 1;
    assert(warp_service_uid() == 0);
    read_error = 0;
    rows(ROW "truncated");
    assert(warp_service_uid() == 0);
    fclose(packages);
    packages = NULL;
}
static void test_node(void)
{
    rows(ROW);
    warp_delegate();
    warp_mount();
    assert(!forks && !writes && !mounts);
    present = bootdev = 1;
    warp_delegate();
    assert(!forks);
    bootdev = 0;
    node_mode = S_IFREG | 0666;
    warp_delegate();
    assert(!forks);
    node_mode = S_IFREG | 0644;
    mismatched = 1;
    warp_mount();
    assert(!mounts);
    mismatched = 0;
    fail_remount = 1;
    warp_mount();
    assert(mounts == 2 && undos == 1);
    fail_remount = 0;
    warp_mount();
    assert(mounts == 4 && undos == 1);
    switch (setjmp(child)) {
    case 0: warp_delegate(); abort();
    case 1: break;
    default: abort();
    }
    assert(forks == 1 && writes == 1 && assigned == 10123);
    fclose(packages);
}
int main(void)
{
    test_uid();
    test_node();
    return 0;
}
"""


class WarpAccess(unittest.TestCase):
    def test_uid_and_optional_node(self):
        with TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", HERE, "-x", "c", "-", "-o", exe],
                           text=True, input=FIXTURE, check=True)
            subprocess.run([exe], check=True)

    def test_guest_sysfs_stays_read_only(self):
        source = (HERE / "framework-loop.c").read_text()
        start = source.index('#include "warp-access.h"')
        bind = source.index("warp_mount();", start)
        seal = source.index('ROOT "/sys",NULL,MS_REMOUNT|MS_BIND|MS_RDONLY', bind)
        self.assertLess(seal, source.index('chroot(".")'))


if __name__ == "__main__":
    unittest.main()
