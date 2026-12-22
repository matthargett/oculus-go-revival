#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the optional tmpfs marker policy off-device, leaving SRC alone."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
ORIGINAL = "21dfb7680b3e4dc0d9f7f52cc2f2d93d012481a93d72801fb574023cbf548eb3"
PATCHED = "e13fb0ab3f9fd2b6b0e055e7a12e7deffcc071e2f050c2083e8615fac0878960"


def kernel_source(tree, scratch):
    data = (tree / "mm/shmem.c").read_bytes()
    path = scratch / "mm/shmem.c"
    if sha256(data).hexdigest() == ORIGINAL:
        path.parent.mkdir()
        path.write_bytes(data)
        patch = (HERE / "pacific-tmpfs-xattrs.patch").read_bytes()
        subprocess.run(["patch", "-p1", "-f", "-F0"], input=patch, cwd=scratch, check=True)
        data = path.read_bytes()
    if sha256(data).hexdigest() != PATCHED:
        raise SystemExit("Expected the pinned Pacific mm/shmem.c before or after the optional patch")
    return data.decode()


def fixture(source):
    # Execute the actual validator and new parser branch with minimal host types.
    start = source.index("static int shmem_xattr_validate(")
    validator = source[start:source.index("static ssize_t shmem_getxattr(", start)]
    start = source.index('if (!strcmp(this_char, "android_xattrs")) {')
    option = source[start:source.index(' else if (!strcmp(this_char,"mpol")) {', start)]
    return """
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>

#define ARRAY_SIZE(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define XATTR_SECURITY_PREFIX "security."
#define XATTR_TRUSTED_PREFIX "trusted."
#define XATTR_SECURITY_PREFIX_LEN (sizeof(XATTR_SECURITY_PREFIX) - 1)
#define XATTR_TRUSTED_PREFIX_LEN (sizeof(XATTR_TRUSTED_PREFIX) - 1)
#define IS_ENABLED(key) (enabled)
struct super_block { void *s_fs_info; };
struct inode { struct super_block *i_sb; unsigned i_mode; };
struct shmem_mount { bool android_xattrs; };
""" + validator + """
static int parse(bool *android_xattrs, const char *value, bool remount, bool enabled)
{
    const char *this_char = "android_xattrs";
    """ + option + """
    return 0;
bad_val:
    return -EINVAL;
}

int main(void)
{
    struct shmem_mount m = {0}, other = {0};
    struct super_block opt = {&m}, plain = {&other};
    struct inode sb = {&opt, 0040700}, os = {&plain, 0040700};
    struct inode db = {&opt, 0100600}, off = {&plain, 0100600};
    const char *names[] = {"user.default", "user.serial", "user.inode_cache",
        "user.inode_code_cache", "user.cache_tombstone", "user.cache_group"};
    const char *bad[] = {"user.", "user.encoding", "user.serial2", "user.serial.extra",
        "user.default.", "user.inode", "user.inode_cachez", "user.serial ", "other"};

    assert(parse(NULL, "1", true, true) == -EINVAL);
    assert(parse(&m.android_xattrs, "1", false, false) == -EINVAL);
    assert(parse(&m.android_xattrs, "0", false, true) == -EINVAL);
    assert(parse(&m.android_xattrs, "yes", false, true) == -EINVAL);
    assert(!m.android_xattrs);
    assert(!parse(&m.android_xattrs, "1", false, true));
    assert(m.android_xattrs);
    for (int i = 0; i < ARRAY_SIZE(names); ++i) {
        assert(shmem_xattr_validate(&os, names[i], 0) == -EOPNOTSUPP);
        assert(shmem_xattr_validate(&sb, names[i], 0) == 0);
        assert(shmem_xattr_validate(&sb, names[i], 64) == 0);
        assert(shmem_xattr_validate(&sb, names[i], 65) == -E2BIG);
    }
    /* Directory, symlink and device modes cannot carry the database key. */
    struct inode link = {&opt, 0120777}, device = {&opt, 0020600};
    assert(shmem_xattr_validate(&link, "user.uuid", 36) == -EOPNOTSUPP);
    assert(shmem_xattr_validate(&device, "user.uuid", 36) == -EOPNOTSUPP);
    assert(shmem_xattr_validate(&db, "user.uuid", 0) == 0);
    assert(shmem_xattr_validate(&db, "user.uuid", 36) == 0);
    assert(shmem_xattr_validate(&db, "user.uuid", 37) == -E2BIG);
    assert(shmem_xattr_validate(&sb, "user.uuid", 36) == -EOPNOTSUPP);
    assert(shmem_xattr_validate(&off, "user.uuid", 36) == -EOPNOTSUPP);
    assert(shmem_xattr_validate(&db, "user.uuid.extra", 36) == -EOPNOTSUPP);
    assert(shmem_xattr_validate(&db, "user.extdbsessionid", 36) == -EOPNOTSUPP);
    for (int i = 0; i < ARRAY_SIZE(bad); ++i)
        assert(shmem_xattr_validate(&sb, bad[i], 0) == -EOPNOTSUPP);
    assert(!shmem_xattr_validate(&sb, "security.selinux", 150));
    assert(!shmem_xattr_validate(&os, "trusted.foo", 150));
    assert(shmem_xattr_validate(&sb, "trusted.", 0) == -EINVAL);
    assert(shmem_xattr_validate(&os, "security.", 0) == -EINVAL);
    return 0;
}
"""


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        work = Path(tmp)
        code = fixture(kernel_source(args.src, work))
        cc = shlex.split(os.environ.get("HOSTCC", "cc"))
        exe = work / "test"
        subprocess.run([*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                        "-x", "c", "-", "-o", exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True)
    print("tmpfs checks passed for opt-in, remount, exact names, UUID file type, size and isolation")
