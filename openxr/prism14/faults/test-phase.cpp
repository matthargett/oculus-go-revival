// SPDX-License-Identifier: GPL-3.0-only
#include <cassert>
#include <cstring>
#include <cstdio>
#include <sys/resource.h>

static long minorCount,majorCount;
static char line[512];
static int mock(int,struct rusage *out) {
    out->ru_minflt=minorCount;out->ru_majflt=majorCount;
    return 0;
}
#define getrusage(who,out) mock(1,out)
#define LOG(...) std::snprintf(line,sizeof(line),__VA_ARGS__)
#include "phase.h"

int main() {
    for(unsigned i=0;i<152;++i) {
        minorCount+=1;
        faults.start();
        minorCount+=i<24 ? 10000 : 2;
        faults.mark(FaultPhase::Begin);
        minorCount+=3;
        faults.mark(FaultPhase::Draw);
        minorCount+=4;
        faults.mark(FaultPhase::Draw);
        if(i==32)++majorCount;
        faults.mark(FaultPhase::End);
        faults.finish("scene");
        if(i<87)assert(!line[0]);
        if(i==87) {
            assert(std::strstr(line,"api=scene n=88 window=64 valid=1"));
            assert(std::strstr(line,"begin=128 "));
            assert(std::strstr(line,"draw=448 "));
            assert(std::strstr(line,"outside=64 maj=1"));
        }
    }
    assert(std::strstr(line,"n=152 window=64 valid=1"));
    assert(std::strstr(line,"outside=64 maj=0"));
}
