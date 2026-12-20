// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

// Private Adreno 530 probe. Sample new, readable mappings of this process
// only. Never write to KGSL, log addresses, or copy command data to a file.
namespace mrt {
constexpr size_t words=1024;
struct Page {
    uintptr_t start;
    uint32_t original[words];
};
static Page pages[64];
static uintptr_t known[512];
static unsigned previous, count, runs;

static bool readPage(uintptr_t start, uint32_t *out) {
    // A mapping may disappear. Let the kernel check the entire source range.
    int fds[2];
    if (pipe2(fds,O_CLOEXEC|O_NONBLOCK)) return false;
    constexpr size_t bytes=words*sizeof(*out);
    bool ok=write(fds[1],reinterpret_cast<const void*>(start),bytes)==bytes &&
            read(fds[0],out,bytes)==bytes;
    close(fds[1]);
    close(fds[0]);
    return ok;
}

static void mappings(bool beforeRecording) {
    FILE *fp=fopen("/proc/self/maps","re");
    if (!fp) return;
    char line[1024],mode[9];
    unsigned long start,end;
    while (fgets(line,sizeof(line),fp)) {
        if (!strstr(line,"/dev/kgsl-3d0") || sscanf(line,"%lx-%lx %8s",&start,&end,mode)!=3 ||
            mode[0]!='r' || end-start>0x20000 || (end-start)%4096) continue;
        if (beforeRecording) {
            if (previous<512) known[previous++]=start;
            continue;
        }
        bool old=false;
        for (unsigned i=0;i<previous;++i) if (start==known[i]) old=true;
        for (;!old && start<end && count<64;start+=4096) {
            if (readPage(start,pages[count].original)) pages[count++].start=start;
        }
    }
    fclose(fp);
}

static uint64_t pair(const uint32_t *p) {
    return uint64_t(p[0])|(uint64_t(p[1])<<32);
}

// Only the 35-word state block and 37-word CP_MEM_WRITE from this driver.
// Check that an original packet targeted this block and its complete payload
// matches the observed state. Compare numeric addresses, never follow them.
static bool patchMatches(uintptr_t target,const uint32_t *state) {
    for (unsigned i=0;i<count;++i) {
        const uint32_t *src=pages[i].original;
        for (unsigned j=0;j+38<=words;++j) {
            if (src[j]==0x703d0025 && pair(src+j+1)==target &&
                !memcmp(src+j+3,state,35*sizeof(*state))) return true;
        }
    }
    return false;
}

static void inspect(bool afterFence) {
    unsigned readable=0, blocks=0, moved=0, matched=0, other=0, bytes=0;
    for (unsigned i=0;i<count;++i) {
        const auto &page=pages[i];
        uint32_t data[words];
        if (!readPage(page.start,data)) continue;
        ++readable;
        for (unsigned j=0;j+35<=words;++j) {
            const auto *a=page.original+j, *b=data+j;
            // RB_MRT[0] and RB_MRT_FLAG_BUFFER[0] packets. Skip inline copies.
            if (a[0]!=0x40e10185 || a[24]!=0x40e15285 || a[30]!=0x40e24304 ||
                (j>=3 && a[-3]==0x703d0025)) continue;
            ++blocks;
            if (!memcmp(a,b,35*sizeof(*a))) continue;
            const uint64_t stride=uint64_t(a[27])<<6;
            if (!stride || stride>32*1024*1024 || b[24]!=a[24] || b[30]!=a[30] ||
                pair(b+28)-pair(a+28)!=stride || pair(b+31)-pair(a+31)!=stride) {
                ++other;
                continue;
            }
            ++moved;
            bytes=uint32_t(stride);
            if (patchMatches(page.start+4*j,b)) ++matched;
        }
    }
    LOG("XR_MRT submit=%u phase=%s pages=%u/%u blocks=%u moved=%u matched=%u other=%u bytes=%u",
        runs+1,afterFence?"fenced":"before",readable,count,blocks,moved,matched,other,bytes);
    if (afterFence) ++runs;
}
} // namespace mrt
