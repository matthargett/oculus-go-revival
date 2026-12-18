#!/bin/sh
# Host-only property, context and allocation tests with no KGSL device.
set -eu
src=${1:?expected the 4.4 source tree}
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-kgsl.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cp "$src/include/uapi/linux/msm_kgsl.h" "$tmp"
if [ "$(uname -s)" = Darwin ]; then
    # The mock and its caller share the host ioctl encodings. The actual
    # ARM64 build uses Android's sysroot and the same kernel UAPI structs.
    mkdir "$tmp/linux" "$tmp/sys"
    touch "$tmp/linux/types.h" "$tmp/linux/ioctl.h"
    echo '#include <sys/types.h>' >"$tmp/sys/sysmacros.h"
fi
cat >"$tmp/test.c" <<'C'
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>
static int mock_ioctl(int, unsigned long, void *);
static void *mock_map(void *, size_t, int, int, int, off_t);
static int mock_unmap(void *, size_t);
static void report(const char *fmt, ...) { (void)fmt; }

#define ioctl mock_ioctl
#define mmap mock_map
#define munmap mock_unmap
#include "probe-kgsl.h"

enum fault {
    OK, NO_INFO, NO_MMU, WRONG_GPU, BAD_PFP, BAD_PM4, NO_CTX, NO_PAGE,
    NO_LOOKUP, WRONG_MAPPING, SHORT_PAGE, NO_MAP, NO_UNMAP, NO_FREE, NO_DESTROY
};
static enum fault fault;
static int contexts, allocations, mappings;
static uint32_t page[1024];

static int mock_ioctl(int fd, unsigned long operation, void *p)
{
    assert(fd == 7);
    switch (operation) {
    case IOCTL_KGSL_DEVICE_GETPROPERTY: {
        struct kgsl_device_getproperty *q = p;
        switch (q->type) {
        case KGSL_PROP_DEVICE_INFO: {
            struct kgsl_devinfo *d = q->value;
            assert(q->sizebytes == sizeof(*d));
            if (fault == NO_INFO) return -1;
            d->chip_id = fault == WRONG_GPU ? 0x05040000 : 0x05030004;
            d->mmu_enabled = fault != NO_MMU;
            d->gmem_sizebytes = 1u << 20;
            return 0;
        }
        case KGSL_PROP_DEVICE_BITNESS:
            assert(q->sizebytes == sizeof(unsigned));
            *(unsigned *)q->value = 48;
            return 0;
        case KGSL_PROP_UCODE_VERSION: {
            struct kgsl_ucode_version *u = q->value;
            assert(q->sizebytes == sizeof(*u));
            u->pm4 = fault == BAD_PM4 ? 15 : 23;
            u->pfp = fault == BAD_PFP ? 12 : 14;
            return 0;
        }
        case KGSL_PROP_GPMU_VERSION:
            assert(q->sizebytes == sizeof(struct kgsl_gpmu_version));
            return 0;
        }
        break;
    }
    case IOCTL_KGSL_DRAWCTXT_CREATE: {
        struct kgsl_drawctxt_create *c = p;
        assert(!contexts && (c->flags & KGSL_CONTEXT_PREAMBLE) &&
               (c->flags & KGSL_CONTEXT_NO_GMEM_ALLOC));
        if (fault == NO_CTX) return -1;
        ++contexts;
        c->drawctxt_id = 9;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_ALLOC_ID: {
        struct kgsl_gpumem_alloc_id *a = p;
        assert(contexts == 1 && !allocations && a->size == sizeof(page));
        if (fault == NO_PAGE) return -1;
        ++allocations;
        a->id = 42;
        a->mmapsize = 8192;
        a->gpuaddr = 4096;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_GET_INFO: {
        struct kgsl_gpumem_get_info *i = p;
        assert(allocations == 1 && i->id == 42);
        if (fault == NO_LOOKUP) return -1;
        i->mmapsize = 8192;
        i->size = fault == SHORT_PAGE ? 2048 : 4096;
        i->gpuaddr = fault == WRONG_MAPPING ? 8192 : 4096;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_FREE_ID:
        assert(!mappings && allocations == 1);
        assert(((struct kgsl_gpumem_free_id *)p)->id == 42);
        --allocations;
        return fault == NO_FREE ? -1 : 0;
    case IOCTL_KGSL_DRAWCTXT_DESTROY:
        assert(!allocations && contexts == 1);
        assert(((struct kgsl_drawctxt_destroy *)p)->drawctxt_id == 9);
        --contexts;
        return fault == NO_DESTROY ? -1 : 0;
    }
    assert(0);
    return -1;
}

static void *mock_map(void *ptr, size_t len, int prot, int flags, int fd, off_t offset)
{
    assert(ptr == NULL && len == sizeof(page) && prot == (PROT_READ | PROT_WRITE));
    assert(flags == MAP_SHARED && fd == 7 && offset == 42 * 4096);
    assert(!mappings && allocations == 1);
    if (fault == NO_MAP) return MAP_FAILED;
    ++mappings;
    page[0] = page[1023] = 0;
    return page;
}

static int mock_unmap(void *ptr, size_t len)
{
    assert(ptr == page && len == sizeof(page) && mappings == 1);
    assert(page[0] && page[1023] && page[0] != page[1023]);
    --mappings;
    return fault == NO_UNMAP ? -1 : 0;
}

int main(void)
{
    (void)probe_kgsl; /* Never attempt device access on the host. */
    for (fault = OK; fault <= NO_DESTROY; ++fault) {
        assert(kg_probe_device(7, 23, 14) == (fault == OK));
        assert(!contexts && !allocations && !mappings);
    }
    puts("Pacific KGSL mock device and 14 failure paths passed");
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$tmp" -I"$here" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
