// SPDX-License-Identifier: GPL-2.0-only
// Pacific RAM diagnostic. One fixed A530 IB in a normal KGSL allocation.
#ifndef PACIFIC_PROBE_KGSL_H
#define PACIFIC_PROBE_KGSL_H
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#ifndef __user
#define __user
#endif
#ifndef PACIFIC_KGSL_HEADER
#define PACIFIC_KGSL_HEADER "msm_kgsl.h"
#endif
#include PACIFIC_KGSL_HEADER

_Static_assert(sizeof(void *) == 8, "KGSL probe needs 64-bit userspace");
_Static_assert(sizeof(struct kgsl_devinfo) == 40, "KGSL devinfo ABI");
_Static_assert(sizeof(struct kgsl_gpumem_alloc_id) == 48, "KGSL alloc ABI");

static int kg_probe_property(int fd, unsigned type, void *data, size_t size)
{
    struct kgsl_device_getproperty p = { .type = type, .value = data, .sizebytes = size };
    if (ioctl(fd, IOCTL_KGSL_DEVICE_GETPROPERTY, &p) == 0)
        return 0;
    report("kgsl property=%u errno=%d", type, errno);
    return -1;
}

_Static_assert(sizeof(struct kgsl_command_object) == 32, "KGSL IB ABI");
_Static_assert(sizeof(struct kgsl_gpu_command) == 64, "KGSL command ABI");

// Cache maintenance is a no-op for the driver's default write-combined maps.
// Complete CPU stores before handing off and order reads after retirement.
static void kg_probe_barrier(void)
{
#ifdef __aarch64__
    __asm__ __volatile__("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

// A530 type-7 headers from drivers/gpu/msm/adreno_pm4types.h. This is a fixed
// command-processor smoke test. It draws no pixels and executes no shaders.
static int kg_probe_submit(int fd, unsigned context, const struct kgsl_gpumem_alloc_id *a,
                           volatile uint32_t *words)
{
    enum { result = 512 };
    const uint32_t sentinel = 0x53005300u, guard = 0xa5a55a5au;
    const uint64_t target = a->gpuaddr + result * sizeof(*words);
    const uint32_t ib[] = {
        0x70100001u, 0,                         // cp_type7_packet(CP_NOP, 1)
        0x703d8003u, (uint32_t)target, (uint32_t)(target >> 32), sentinel
        // cp_type7_packet(CP_MEM_WRITE, 3), GPU address low/high, one word
    };
    struct kgsl_command_object command = {
        .gpuaddr = a->gpuaddr, .id = a->id, .size = sizeof(ib), .flags = KGSL_CMDLIST_IB
    };
    struct kgsl_gpu_command submit = {
        .context_id = context, .cmdlist = (uintptr_t)&command,
        .cmdsize = sizeof(command), .numcmds = 1
    };
    struct kgsl_device_waittimestamp_ctxtid wait = { .context_id = context, .timeout = 1000 };
    struct kgsl_cmdstream_readtimestamp_ctxtid retired = {
        .context_id = context, .type = KGSL_TIMESTAMP_RETIRED
    };
    struct kgsl_gpumem_sync_cache sync = { .id = a->id, .op = KGSL_GPUMEM_CACHE_TO_GPU };

    // The only write target is in the middle of this same ordinary allocation,
    // on another cache line and outside the 24-byte indirect buffer.
    for (unsigned i = 0; i < sizeof(ib) / sizeof(*ib); ++i)
        words[i] = ib[i];
    words[result - 1] = words[result + 1] = words[1023] = guard;
    words[result] = 0;
    kg_probe_barrier();
    if (words[0] != ib[0] || words[result] || words[1023] != guard) {
        report("kgsl CPU mapping check failed");
        return 0;
    }
    if (ioctl(fd, IOCTL_KGSL_GPUMEM_SYNC_CACHE, &sync)) {
        report("kgsl cache clean errno=%d", errno);
        return 0;
    }
    if (ioctl(fd, IOCTL_KGSL_GPU_COMMAND, &submit)) {
        report("kgsl submit errno=%d", errno);
        return 0;
    }
    if (!submit.timestamp) {
        report("kgsl zero timestamp on new context");
        return 0;
    }
    wait.timestamp = submit.timestamp;
    if (ioctl(fd, IOCTL_KGSL_DEVICE_WAITTIMESTAMP_CTXTID, &wait)) {
        report("kgsl wait ts=%u errno=%d", submit.timestamp, errno);
        return 0;
    }
    if (ioctl(fd, IOCTL_KGSL_CMDSTREAM_READTIMESTAMP_CTXTID, &retired)) {
        report("kgsl read timestamp errno=%d", errno);
        return 0;
    }
    sync.op = KGSL_GPUMEM_CACHE_FROM_GPU;
    if (ioctl(fd, IOCTL_KGSL_GPUMEM_SYNC_CACHE, &sync)) {
        report("kgsl cache invalidate errno=%d", errno);
        return 0;
    }
    kg_probe_barrier();
    uint32_t readback = words[result];
    int intact = words[result - 1] == guard && words[result + 1] == guard && words[1023] == guard;
    for (unsigned i = 0; i < sizeof(ib) / sizeof(*ib); ++i)
        intact &= words[i] == ib[i];
    report("kgsl CP ts=%u retired=%u readback=%08x guards=%s",
           submit.timestamp, retired.timestamp, readback, intact ? "OK" : "FAIL");
    // This fresh context has exactly one command and no subsequent producer.
    return retired.timestamp == submit.timestamp && readback == sentinel && intact;
}

static int kg_probe_page(int fd, unsigned context, struct kgsl_gpumem_free_id *release)
{
    struct kgsl_gpumem_alloc_id a = { .size = 4096 };
    struct kgsl_gpumem_get_info info = {0};
    if (ioctl(fd, IOCTL_KGSL_GPUMEM_ALLOC_ID, &a)) {
        report("kgsl alloc errno=%d", errno);
        return 0;
    }
    info.id = release->id = a.id;
    if (!a.id || ioctl(fd, IOCTL_KGSL_GPUMEM_GET_INFO, &info)) {
        report("kgsl lookup failed id=%u errno=%d", a.id, errno);
        return 0;
    }
    // kgsl_ioctl_gpumem_alloc_id forces 32-bit GPU virtual addresses on 4.4.
    if (!a.gpuaddr || (a.gpuaddr & 4095) || a.gpuaddr > UINT32_MAX - 4095u ||
        a.size != 4096 || a.mmapsize < a.size || a.flags != info.flags ||
        (a.flags & (KGSL_MEMFLAGS_SECURE | KGSL_MEMFLAGS_GPUREADONLY)) ||
        info.id != a.id || info.gpuaddr != a.gpuaddr || info.size != a.size ||
        info.mmapsize != a.mmapsize) {
        report("kgsl inconsistent allocation size=%zu footprint=%zu", a.size, a.mmapsize);
        return 0;
    }
    void *p = mmap(NULL, a.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)a.id * 4096);
    if (p == MAP_FAILED) {
        report("kgsl mmap errno=%d", errno);
        return 0;
    }
    int ok = kg_probe_submit(fd, context, &a, p);
    if (munmap(p, a.size)) {
        report("kgsl unmap errno=%d", errno);
        ok = 0;
    }
    return ok;
}

static int kg_probe_device(int fd, uint32_t expected_pm4, uint32_t expected_pfp)
{
    struct kgsl_devinfo device = {0};
    struct kgsl_ucode_version ucode = {0};
    struct kgsl_gpmu_version gpmu = {0};
    struct kgsl_drawctxt_create ctx = {
        .flags = KGSL_CONTEXT_PREAMBLE | KGSL_CONTEXT_NO_GMEM_ALLOC | KGSL_CONTEXT_PER_CONTEXT_TS
    };
    struct kgsl_drawctxt_destroy destroy = {0};
    unsigned bits = 0;
    if (kg_probe_property(fd, KGSL_PROP_DEVICE_INFO, &device, sizeof(device)) ||
        kg_probe_property(fd, KGSL_PROP_DEVICE_BITNESS, &bits, sizeof(bits)) ||
        kg_probe_property(fd, KGSL_PROP_UCODE_VERSION, &ucode, sizeof(ucode)) ||
        kg_probe_property(fd, KGSL_PROP_GPMU_VERSION, &gpmu, sizeof(gpmu)))
        return 0;
    report("kgsl chip=%08x mmu=%u bits=%u gmem=%zu pm4=%x pfp=%x gpmu=%u.%u",
           device.chip_id, device.mmu_enabled, bits, device.gmem_sizebytes,
           ucode.pm4, ucode.pfp, gpmu.major, gpmu.minor);
    // adreno_getproperty leaves the legacy gpu_id field zero on this kernel.
    if ((device.chip_id >> 8) != 0x50300 || !device.mmu_enabled ||
        device.gmem_sizebytes != (1u << 20) || !ucode.pm4 || !ucode.pfp ||
        ucode.pm4 != expected_pm4 || ucode.pfp != expected_pfp) {
        report("kgsl unexpected hardware or firmware versions");
        return 0;
    }
    if (ioctl(fd, IOCTL_KGSL_DRAWCTXT_CREATE, &ctx)) {
        report("kgsl context errno=%d", errno);
        return 0;
    }
    destroy.drawctxt_id = ctx.drawctxt_id;
    struct kgsl_gpumem_free_id release = {0};
    int ok = kg_probe_page(fd, ctx.drawctxt_id, &release);
    // Detach drains outstanding work on a failed wait. Never release a GPU
    // address while the queue could still use it. Closing fd is the fallback.
    if (ioctl(fd, IOCTL_KGSL_DRAWCTXT_DESTROY, &destroy)) {
        report("kgsl destroy errno=%d", errno);
        return 0;
    }
    if (release.id && ioctl(fd, IOCTL_KGSL_GPUMEM_FREE_ID, &release)) {
        report("kgsl free errno=%d", errno);
        ok = 0;
    }
    return ok;
}

static void probe_kgsl(void)
{
    const char *node = "/dev/kgsl-3d0";
    unsigned maj = 0, min = 0;
    FILE *sys = fopen("/sys/class/kgsl/kgsl-3d0/dev", "r");
    if (!sys) {
        report("kgsl no sysfs device errno=%d", errno);
        return;
    }
    int count = fscanf(sys, "%u:%u", &maj, &min);
    fclose(sys);
    if (count != 2 || !maj || maj > 4095 || min > 1048575) {
        report("kgsl invalid device number");
        return;
    }
    // The kernel reads the second word of each A530 command processor image.
    static const char *const names[] = {
        "/lib/firmware/a530_pm4.fw", "/lib/firmware/a530_pfp.fw",
        "/lib/firmware/a530v3_gpmu.fw2", "/lib/firmware/a530v3_seq.fw2",
        "/lib/firmware/a530_zap.mdt", "/lib/firmware/a530_zap.b02"
    };
    uint32_t versions[2] = {0};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        uint32_t words[2] = {0};
        int fw = open(names[i], O_RDONLY | O_CLOEXEC);
        int complete = fw >= 0 && read(fw, words, sizeof(words)) == sizeof(words);
        if (fw >= 0)
            close(fw);
        if (!complete) {
            report("kgsl absent or short %s", names[i]);
            return;
        }
        if (i < 2)
            versions[i] = words[1];
    }
    dev_t dev = makedev(maj, min);
    if (mknod(node, S_IFCHR | 0600, dev) && errno != EEXIST) {
        report("kgsl mknod errno=%d", errno);
        return;
    }
    struct stat st;
    if (lstat(node, &st) || !S_ISCHR(st.st_mode) || st.st_rdev != dev) {
        report("kgsl unexpected device node");
        return;
    }
    report("kgsl first open %u:%u", maj, min);
    int fd = open(node, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        report("kgsl open errno=%d", errno);
        return;
    }
    int ok = kg_probe_device(fd, versions[0], versions[1]);
    if (close(fd)) {
        report("kgsl close errno=%d", errno);
        ok = 0;
    }
    report("kgsl 4KiB mapping and CP submission %s", ok ? "OK" : "FAIL");
}
#endif
