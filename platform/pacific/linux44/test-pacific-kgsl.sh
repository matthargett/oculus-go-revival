#!/bin/sh
# Host-only property, context, allocation and command tests with no KGSL device.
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
# Use the production 4.4 PM4 header helpers as a reference for the fixed IB.
pm4="$src/drivers/gpu/msm/adreno_pm4types.h"
{
    echo 'typedef unsigned int uint;'
    grep -E '^#define (CP_TYPE7_PKT|CP_NOP|CP_MEM_WRITE)[[:space:]]+' "$pm4"
    sed -n '/^static inline uint pm4_calc_odd_parity_bit(/,/^}/p;
            /^static inline uint cp_type7_packet(/,/^}/p' "$pm4"
} >"$tmp/pm4.h"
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
#include "pm4.h"

enum fault {
    OK, NO_INFO, NO_MMU, WRONG_GPU, BAD_PFP, BAD_PM4, NO_CTX, NO_PAGE,
    NO_LOOKUP, WRONG_MAPPING, SHORT_PAGE, READ_ONLY, SECURE, MISALIGNED,
    TOO_HIGH, NO_MAP, NO_CLEAN, NO_SUBMIT, ZERO_TS, TIMEOUT, NO_RETIRED, STALE_TS,
    NO_INVALIDATE, NO_WRITE, WRONG_WRITE, BAD_GUARD, BAD_IB, NO_UNMAP, NO_FREE, NO_DESTROY
};
static enum fault fault;
static int contexts, allocations, mappings;
static uint32_t page[1024], pending;
static uint64_t gpuaddr;
static unsigned flags;
static enum { IDLE, CLEAN, QUEUED, RETIRED, READ, DONE } stage;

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
        a->gpuaddr = gpuaddr;
        a->flags = flags;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_GET_INFO: {
        struct kgsl_gpumem_get_info *i = p;
        assert(allocations == 1 && i->id == 42);
        if (fault == NO_LOOKUP) return -1;
        i->mmapsize = 8192;
        i->size = fault == SHORT_PAGE ? 2048 : 4096;
        i->gpuaddr = fault == WRONG_MAPPING ? 8192 : gpuaddr;
        i->flags = flags;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_SYNC_CACHE: {
        struct kgsl_gpumem_sync_cache *sync = p;
        assert(contexts && allocations && mappings && sync->id == 42 && !sync->gpuaddr);
        if (sync->op == KGSL_GPUMEM_CACHE_TO_GPU) {
            assert(stage == IDLE);
            if (fault == NO_CLEAN) return -1;
            stage = CLEAN;
        } else {
            assert(stage == READ && sync->op == KGSL_GPUMEM_CACHE_FROM_GPU);
            if (fault == NO_INVALIDATE) return -1;
            if (fault != NO_WRITE) page[512] = pending;
            if (fault == WRONG_WRITE) page[512] ^= 1u;
            if (fault == BAD_GUARD) page[513] ^= 1u;
            if (fault == BAD_IB) page[0] ^= 1u;
            stage = DONE;
        }
        return 0;
    }
    case IOCTL_KGSL_GPU_COMMAND: {
        struct kgsl_gpu_command *q = p;
        assert(stage == CLEAN && contexts && allocations && mappings);
        assert(q->context_id == 9 && q->numcmds == 1 && q->cmdlist);
        assert(!q->flags && !q->numobjs && !q->numsyncs);
        const struct kgsl_command_object *ib = (const void *)(uintptr_t)q->cmdlist;
        assert(q->cmdsize == sizeof(*ib) && !ib->offset && ib->gpuaddr == gpuaddr);
        assert(ib->id == 42 && ib->size == 24 && ib->flags == KGSL_CMDLIST_IB);
        assert(page[0] == cp_type7_packet(CP_NOP, 1) && page[1] == 0);
        assert(page[2] == cp_type7_packet(CP_MEM_WRITE, 3));
        uint64_t target = ((uint64_t)page[4] << 32) | page[3];
        assert(target == gpuaddr + 2048 && page[512] == 0 && page[5] == 0x53005300u);
        assert(page[511] && page[513]);
        if (fault == NO_SUBMIT) return -1;
        q->timestamp = fault == ZERO_TS ? 0 : 71;
        pending = page[5];
        stage = QUEUED;
        return 0;
    }
    case IOCTL_KGSL_DEVICE_WAITTIMESTAMP_CTXTID: {
        struct kgsl_device_waittimestamp_ctxtid *w = p;
        assert(stage == QUEUED && w->context_id == 9 && w->timestamp == 71);
        assert(w->timeout == 1000);
        if (fault == TIMEOUT) { errno = ETIMEDOUT; return -1; }
        stage = RETIRED;
        return 0;
    }
    case IOCTL_KGSL_CMDSTREAM_READTIMESTAMP_CTXTID: {
        struct kgsl_cmdstream_readtimestamp_ctxtid *r = p;
        assert(stage == RETIRED && r->context_id == 9 && r->type == KGSL_TIMESTAMP_RETIRED);
        if (fault == NO_RETIRED) return -1;
        r->timestamp = fault == STALE_TS ? 70 : 71;
        stage = READ;
        return 0;
    }
    case IOCTL_KGSL_GPUMEM_FREE_ID:
        assert(!contexts && !mappings && allocations == 1);
        assert(((struct kgsl_gpumem_free_id *)p)->id == 42);
        --allocations;
        return fault == NO_FREE ? -1 : 0;
    case IOCTL_KGSL_DRAWCTXT_DESTROY:
        assert(!mappings && contexts == 1);
        assert(((struct kgsl_drawctxt_destroy *)p)->drawctxt_id == 9);
        if (fault == NO_DESTROY) return -1;
        --contexts;
        return 0;
    }
    assert(0);
    return -1;
}

static void *mock_map(void *ptr, size_t len, int prot, int flags, int fd, off_t offset)
{
    assert(ptr == NULL && len == sizeof(page) && prot == (PROT_READ | PROT_WRITE));
    assert(flags == MAP_SHARED && fd == 7 && offset == 42 * 4096);
    assert(contexts && !mappings && allocations == 1);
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
        stage = IDLE;
        gpuaddr = fault == MISALIGNED ? 4097 : fault == TOO_HIGH ? 0x100000000ull : 0xfffff000u;
        flags = fault == READ_ONLY ? KGSL_MEMFLAGS_GPUREADONLY :
                fault == SECURE ? KGSL_MEMFLAGS_SECURE : 0;
        assert(kg_probe_device(7, 23, 14) == (fault == OK));
        if (fault == NO_DESTROY) {
            // The fd owner handles final teardown on close if detach fails.
            assert(allocations == 1 && contexts == 1);
            contexts = allocations = 0;
        }
        if (fault == OK) assert(stage == DONE);
        assert(!contexts && !allocations && !mappings);
    }
    printf("Pacific KGSL mock command and %d failure paths passed\n", NO_DESTROY);
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$tmp" -I"$here" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
