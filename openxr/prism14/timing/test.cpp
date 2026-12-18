// SPDX-License-Identifier: GPL-3.0-only
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <time.h>

static char line[1024];
#define LOG(...) std::snprintf(line,sizeof(line),__VA_ARGS__)
static int64_t wall=1000000000, cpu=0, process=0;
static int sampleClock(clockid_t id,timespec *t) {
    int64_t ns=id==CLOCK_MONOTONIC?wall:(id==CLOCK_THREAD_CPUTIME_ID?cpu:process);
    t->tv_sec=ns/1000000000;t->tv_nsec=ns%1000000000;
    return 0;
}
#define clock_gettime sampleClock
#include "xr-perf.h"
#include "measure.h"
#undef clock_gettime

int main() {
    using namespace xrtiming;
    for(int i=1;i<=36;i++) {
        assert(!line[0]);
        wall+=1000000;
        begin();
        Tick predicted=wall+21000000;
        wall+=2000000;
        afterWait();
        {Span span(Motion);wall+=500000;}
        wall+=12500000;
        beforeEnd();
        {Span span(Present);wall+=3000000;}
        wall+=1000000;cpu+=600000;process+=800000;
        stop(true,predicted);
    }
    assert(strstr(line,"XR_PERF n=24 frame=36 "));
    assert(strstr(line,"fps=50.00 mean=20000 median=20000 p95=20000 max=20000"));
    assert(strstr(line,"gap=1000 wait=2000 app=13000 end=4000 cpu=600 proc=800 pose=500"));
    assert(strstr(line,"present=3000 restore=0 late=-2000"));
    for(int i=24;i>0;--i){
        wall+=i*1000000;
        begin();afterWait();beforeEnd();stop(true,wall);
    }
    assert(strstr(line,"frame=60 "));
    assert(strstr(line,"mean=12500 median=12500 p95=23000 max=24000"));
    stop(false,0);
    assert(!run.frames && !run.n && !run.lastEnd);
    auto &draw=prism::measure::stats;
    for(int i=1;i<=36;i++) {
        draw.start();
        wall+=500000;cpu+=100000;
        draw.sample(1000000,2000000,3000000,6000000);
        draw.finish();
    }
    assert(strstr(line,"wall=500 cpu=100 gpu_n=24 gpu=6000 scene=1000 lighting=2000 resolve=3000"));
    for(int i=0;i<24;i++){
        draw.start();draw.sample(0,0,0,0);draw.finish();
    }
    assert(strstr(line,"gpu_n=0 gpu=-1 scene=-1 lighting=-1 resolve=-1 invalid=24"));
    puts("PASS 12 warm-ups, 24-frame windows, percentiles, CPU, nested timing, reset and invalid GPU data");
}
