// SPDX-License-Identifier: GPL-3.0-only
#include "warp-drain.h"
#include "drain-check.h"
#include <cstdarg>
#include <initializer_list>
#include <cassert>
using frame_history::WarpDrain;
static constexpr int64_t S=WarpDrain::scan;
static void row(WarpDrain &d,int64_t i,int64_t age=44500000,int64_t ready=10000000,int rc=0) {
    auto pose=i*S;
    d.observe(i,pose,pose+1500000,rc,pose+ready,pose+age-12000000,pose+age);
}
static bool take(WarpDrain &d,int64_t i,int64_t elapsed=1500000) {
    auto t=(i+6)*S;
    return d.take(t+elapsed,t,t+S,i+6);
}
struct FakeWindow {
    int calls{},rc{};
    int64_t acquire=30000000,latch=-2,first=-2,dequeue=-2;
};
static int fakePerform(FakeWindow *w,int op,...) {
    ++w->calls;
    assert(op==27);
    va_list ap;
    va_start(ap,op);
    auto id=va_arg(ap,uint64_t);
    int64_t *t[9]{};
    for (auto &arg:t) arg=va_arg(ap,int64_t*);
    va_end(ap);
    assert(id==789);
    assert(!t[0] && t[1] && t[2] && t[3] && !t[4] && !t[5] && !t[6] && t[7] && !t[8]);
    *t[1]=w->acquire;
    *t[2]=w->latch;
    *t[3]=w->first;
    *t[7]=w->dequeue;
    return w->rc;
}
static void checkLiveGate() {
    FakeWindow w;
    frame_history::DrainCheck gate;
    auto allow=[&](bool supported=true,uint64_t id=791) {
        gate.query(&w,fakePerform,supported,id);
        return gate.allows(50000000,51000000,52000000);
    };
    assert(allow());
    assert(!gate.allows(50000000,51000000,54000001));
    assert(!gate.allows(50000000,51000000,50999999));
    assert(!allow(false));
    assert(!allow(true,2));
    assert(w.calls==1);
    w.rc=-22;
    assert(!allow());
    w.rc=0;
    for (int64_t value : { -1LL, 0LL, 40000000LL }) {
        w.latch=value;
        assert(!allow());
        w.latch=-2;
        w.first=value;
        assert(!allow());
        w.first=-2;
        w.dequeue=value;
        assert(!allow());
        w.dequeue=-2;
    }
    w.acquire=-2;
    assert(!allow());
    w.acquire=51000001;
    assert(!allow());
    w.acquire=43000000;
    assert(allow());
    // A queue contraction can occur after the delayed observation.
    w.latch=40070000;
    assert(!allow());
}
int main(){
    checkLiveGate();
    WarpDrain d;
    for(int i=1;i<144;i++){
        row(d,i);
        assert(!take(d,i));
    }
    row(d,144);
    assert(!take(d,143));
    assert(!take(d,144,4100000));
    assert(take(d,144));
    for(int i=145;i<244;i++) {
        row(d,i);
        assert(!take(d,i));  // no rearming on sustained old poses
    }
    for(int i=244;i<256;i++){
        row(d,i,30600000);
        assert(!take(d,i));
    }
    for(int i=256;i<262;i++){
        row(d,i);
        assert(!take(d,i));
    }
    row(d,262);
    assert(take(d,262));
    for(int i=263;i<326;i++) {
        row(d,i,i<271 ? 30600000 : 44500000);
        assert(!take(d,i));  // cooldown still holds
    }
    row(d,326,44500000,19000000);
    assert(!take(d,326));    // ready too close to previous latch
    row(d,327,44500000,10000000,-1);
    for(int i=328;i<334;i++){
        row(d,i);
        assert(!take(d,i));
    }
    row(d,334);
    assert(take(d,334));
    WarpDrain shortQueue;
    for(int i=1;i<280;i++) {
        row(shortQueue,i,30600000);
        assert(!take(shortQueue,i));
    }
}
