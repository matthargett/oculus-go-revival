// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <time.h>
#include <stdint.h>
namespace prism::measure {
using T=int64_t;
inline T now(clockid_t id=CLOCK_MONOTONIC) {
    timespec t;
    return clock_gettime(id,&t)?0:T(t.tv_sec)*1000000000+t.tv_nsec;
}
struct Stats {
    int frame, n, good, bad, busy;
    T wallStart, cpuStart, wall, cpu;
    double total, first, second, last;
    void start(){
        wallStart=now();
        cpuStart=now(CLOCK_THREAD_CPUTIME_ID);
        ++frame;
    }
    void sample(double scene,double lighting,double resolve,double duration) {
        if(!(duration>0 && duration<1.e9)){++bad;return;}
        if(frame<13)return;
        ++good;
        total+=duration;
        first+=scene;second+=lighting;last+=resolve;
    }
    void finish() {
        if(frame<13)return;
        wall+=now()-wallStart;
        cpu+=now(CLOCK_THREAD_CPUTIME_ID)-cpuStart;
        if(++n>=24) {
            auto mean=[&](double ns){return good && ns>=0?int(ns/(good*1000.)):-1;};
            LOG("XR_DRAW n=%d frame=%d wall=%d cpu=%d gpu_n=%d gpu=%d scene=%d lighting=%d resolve=%d invalid=%d pending=%d",
                n,frame,int(wall/(n*1000)),int(cpu/(n*1000)),good,mean(total),mean(first),
                mean(second),mean(last),bad,busy);
            wall=cpu=n=good=bad=busy=0;
            total=first=second=last=0;
        }
    }
};
static Stats stats;
} // namespace prism::measure
