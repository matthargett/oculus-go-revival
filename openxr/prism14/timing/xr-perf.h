// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <android/log.h>
#include <time.h>
#include <stdint.h>

// The three diagnostic clients perform WaitFrame, rendering and EndFrame on
// a single native thread. Poll fences at the original sites, never serialise
// extra GPU work. All durations in logs are microseconds unless labelled.
namespace xrtiming {
using Tick=int64_t;
inline Tick clockNs(clockid_t id=CLOCK_MONOTONIC) {
    timespec t;
    return clock_gettime(id,&t)?0:Tick(t.tv_sec)*1000000000+t.tv_nsec;
}
enum Stage { Gap,Wait,App,End,Thread,Process,Motion,Eye,Fence,Acquire,
             Bind,Submit,Present,Restore,Late,Stages };
constexpr int Window=24;
struct Stats {
    Tick lastEnd, lastThread, lastProcess;
    Tick start, waited, appEnd, cycle, total[Stages], cost[Stages], intervals[Window];
    int frames, n;
};
inline thread_local Stats run;
struct Span {
    int stage;
    Tick then;
    explicit Span(int s):stage(s),then(clockNs()) {}
    ~Span(){run.cost[stage]+=clockNs()-then;}
};
inline void begin() {
    for(auto &value:run.cost)value=0;
    run.start=clockNs();
}
inline void afterWait(){run.waited=clockNs();}
inline void beforeEnd(){run.appEnd=clockNs();}
inline void stop(bool real,Tick predicted) {
    auto &s=run;
    Tick thread=clockNs(CLOCK_THREAD_CPUTIME_ID);
    Tick process=clockNs(CLOCK_PROCESS_CPUTIME_ID);
    Tick now=clockNs();
    if(!real || !s.start || !s.waited || s.appEnd<s.waited) {
        s={};
        return;
    }
    ++s.frames;
    if(s.frames>12 && s.lastEnd) {
        Tick delta=now-s.lastEnd;
        s.cost[Gap]=s.start-s.lastEnd;
        s.cost[Wait]=s.waited-s.start;
        s.cost[App]=s.appEnd-s.waited;
        s.cost[End]=now-s.appEnd;
        s.cost[Thread]=thread-s.lastThread;
        s.cost[Process]=process-s.lastProcess;
        s.cost[Late]=now-predicted;
        s.cycle+=delta;
        for(int i=0;i<Stages;i++) s.total[i]+=s.cost[i];
        int j=s.n++;
        while(j && s.intervals[j-1]>delta) {
            s.intervals[j]=s.intervals[j-1];--j;
        }
        s.intervals[j]=delta;
        if(s.n==Window) {
            auto us=[&](Stage k){return int(s.total[k]/(1000*Window));};
            __android_log_print(ANDROID_LOG_INFO,"PacificXR",
                "XR_PERF n=%d frame=%d mono_ms=%lld fps=%.2f mean=%d median=%d p95=%d max=%d gap=%d wait=%d app=%d end=%d cpu=%d proc=%d pose=%d eye=%d fence=%d acquire=%d bind=%d submit=%d present=%d restore=%d late=%d",
                s.n,s.frames,(long long)(now/1000000),Window*1.e9/s.cycle,
                int(s.cycle/(Window*1000)),int((s.intervals[11]+s.intervals[12])/2000),
                int(s.intervals[22]/1000),int(s.intervals[23]/1000),
                us(Gap),us(Wait),us(App),us(End),us(Thread),us(Process),us(Motion),
                us(Eye),us(Fence),us(Acquire),us(Bind),us(Submit),us(Present),us(Restore),us(Late));
            for(auto &value:s.total)value=0;
            s.cycle=0;s.n=0;
        }
    }
    s.start=s.waited=s.appEnd=0;
    s.lastThread=thread;s.lastProcess=process;s.lastEnd=now;
}
} // namespace xrtiming
