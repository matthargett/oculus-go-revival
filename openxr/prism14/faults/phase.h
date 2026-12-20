// SPDX-License-Identifier: GPL-3.0-only
// One Vulkan recorder per thread. Count CPU-side
// thread minor faults between marks. Emit complete windows after warmup.
#pragma once
#include <sys/resource.h>
namespace {
struct FaultPhase {
    enum Step {
        Wait, Acquire, Enter, Reset, Begin, Transition, RpBegin, Bind, Constants, Vertices,
        Draw, RpEnd, Epilogue, End, Fence, Submit, Present, Count
    };
    long totals[Count]{};
    long prev{},outside{},major{};
    unsigned n{};
    bool valid=true;
    struct rusage usage{};
    void mark(Step k) {
        if(getrusage(RUSAGE_THREAD,&usage)!=0) { valid=false;return; }
        if(usage.ru_minflt<prev) valid=false;
        if(n>=24) totals[k]+=usage.ru_minflt-prev;
        prev=usage.ru_minflt;
    }
    void start() {
        if(getrusage(RUSAGE_THREAD,&usage)!=0) {valid=false;return;}
        if(n>=24) outside+=usage.ru_minflt-prev;
        prev=usage.ru_minflt;
        if(n==24)major=usage.ru_majflt;
    }
    void finish(const char *who) {
        ++n;
        if(n<=24 || (n-24)%64)return;
        LOG("XR_FAULT api=%s n=%u window=64 valid=%d wait=%ld acquire=%ld enter=%ld reset=%ld begin=%ld transition=%ld rpbegin=%ld bind=%ld push=%ld vertex=%ld draw=%ld rpend=%ld epilogue=%ld end=%ld fence=%ld submit=%ld present=%ld outside=%ld maj=%ld",
            who,n,int(valid),totals[Wait],totals[Acquire],totals[Enter],totals[Reset],totals[Begin],
            totals[Transition],totals[RpBegin],totals[Bind],totals[Constants],totals[Vertices],
            totals[Draw],totals[RpEnd],totals[Epilogue],totals[End],totals[Fence],
            totals[Submit],totals[Present],outside,usage.ru_majflt-major);
        for(auto &v:totals)v=0;
        outside=0;major=usage.ru_majflt;
    }
};
static thread_local FaultPhase faults;
}
