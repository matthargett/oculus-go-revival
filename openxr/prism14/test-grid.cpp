// SPDX-License-Identifier: GPL-3.0-only
// c++ -std=c++17 -O2 -fvisibility=hidden -DPACIFIC_GRID=1 -DPACIFIC_GRID_ANCHOR=1 test-grid{,-peer}.cpp -o /tmp/test-grid
#include "panel-clock.h"
#include <assert.h>
#include <stdio.h>

int64_t producerSlot(int64_t,int64_t);
using namespace pacific_grid;

int main() {
    assert(active(72) && active(71.922f) && !active(60) && !active(90));
    constexpr int64_t now=140000000000LL;
#ifndef __ANDROID__
    assert(firstPresent()==0);
#endif
#if PACIFIC_GRID_ANCHOR
    assert(!anchor(now,0) && !anchor(now,-1));
    assert(!anchor(now,now-scan-1) && !anchor(now,now+6*scan+1));
    assert(phaseNs()==0);
    for(int64_t stamp=now;stamp<=now+2*scan;stamp+=6837) {
        assert(anchor(now,stamp));
        int64_t w=next(now,0,scan,0);
        int64_t a=producerSlot(now,0);
        assert(w>=now && w<now+scan && a>=now && a<now+app);
        assert((w+lead-stamp)%scan==0);
        assert((a-offset-w)%scan==0);
        assert(producerSlot(a+1000,a)==a+app);
        const auto g=glProducer(now,0);
        assert(g>=now && g<now+scan);
        assert((g-offset-w)%scan==0);
        assert(glProducer(g+1000,g)==g+scan);
#if PACIFIC_GL_ROLLING
        assert(glProducer(g+scan-1,g)==g+scan);
        assert(glProducer(g+scan+1,g)==g+scan+1);
        int64_t stall=g+11*scan+scan/2;
        assert(glProducer(stall,g)==stall);
        assert(glProducer(stall+1000,stall)==stall+scan);
#else
        assert(glProducer(g+scan+scan/4,g)==g+scan);
        assert(glProducer(g+scan+scan/4+1,g)==g+2*scan);
        assert(glProducer(g+11*scan+scan/2,g)==g+12*scan);
#endif
        assert(next(w+1000,w,scan,0)==w+scan);
    }
    assert(!anchor(0,0) && phaseNs()==0);
#endif
#if PACIFIC_PUBLISH_GUARD
    const auto before=next(now,0,app,offset),due=before+app;
    publish(due-10000000);
    assert(producerSlot(due-5000000,before)==due);
    publish(due-9999999);
    assert(producerSlot(due-5000000,before)==due+app);
    assert(producerSlot(due+1,before)==due);
    assert(producerSlot(due-5000000,0)==due);
    assert(next(due-offset,0,scan,0)==due-offset);
    publish(due+1);
    assert(producerSlot(due-5000000,before)==due);
    publish(0);
    assert(producerSlot(due-5000000,before)==due);
#endif
    for(int64_t tick=scan;tick<=app;tick+=scan) {
        int64_t phase=tick==app?offset:0;
        int64_t last=next(now,0,tick,phase);
        assert(last%tick==phase);
        assert(next(last+tick+tick/4,last,tick,phase)==last+tick);
        assert(next(last+tick+tick/4+1,last,tick,phase)==last+2*tick);
        uint32_t seed=0;
        for(int i=0;i<200000;++i) {
            seed=1664525u*seed+1013904223u;
            int64_t at=last+seed%(i%67?tick:20*tick);
            int64_t due=next(at,last,tick,phase);
            assert(due%tick==phase && due>=last+tick/2);
            assert(due>=at-tick/4 && due<=at+tick*3/2);
            last=(due>at?due:at)+seed%(i%17?200000:5*tick);
        }
    }
    puts("Grid checks passed");
}
