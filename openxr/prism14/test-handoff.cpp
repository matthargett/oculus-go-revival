// SPDX-License-Identifier: GPL-3.0-only
// c++ -std=c++17 -Wall -Wextra -pthread test-handoff.cpp -o /tmp/test-handoff
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <pthread.h>
#include <time.h>

namespace hxp {
static int64_t now;
static int64_t nowNs() {return now;}
}
static int simulate(pthread_cond_t*,pthread_mutex_t*,clockid_t,const timespec*);
#define pthread_cond_clockwait simulate
#include "warp-handoff.h"
#undef pthread_cond_clockwait

static WarpHandoff h;
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static int calls;
static bool timeout;
static int simulate(pthread_cond_t *c,pthread_mutex_t *m,clockid_t clock,const timespec *ts) {
    assert(m==&mutex && c==&h.posted && clock==CLOCK_MONOTONIC);
#if PACIFIC_WARP_GRACE
    assert(ts->tv_sec==1 && ts->tv_nsec==3900000);
#else
    assert(ts->tv_sec==1 && ts->tv_nsec==1900000);
#endif
    if(timeout)return ETIMEDOUT;
    hxp::now+=100000;
    if(++calls==1)return 0;  // spurious wake must preserve absolute timeout
    h.complete();
    h.arm(1013800000); // worker can arm the next ticket before reacquisition
    return 0;
}

int main(){
    assert(!WarpHandoff::until(5,0));
#if PACIFIC_WARP_SLOW_GATE
    assert(!WarpHandoff::until(1,4500002,5000000));
    assert(!WarpHandoff::until(2,4500002,4999999));
    assert(WarpHandoff::until(2,4500002,5000000)==5500002);
    assert(WarpHandoff::until(4000003,4500002,5000000)==9500002);
    assert(WarpHandoff::until(4500002,4500002,5000000)==8500002);
#endif
#if PACIFIC_WARP_EARLY
    assert(!WarpHandoff::until(1,2500002));
    assert(WarpHandoff::until(2,2500002)==4000002);
    assert(WarpHandoff::until(1,2)==4000001);
#else
    assert(!WarpHandoff::until(1,2));
#endif
#if PACIFIC_WARP_GRACE
    assert(WarpHandoff::until(2,2)==4000002);
    assert(WarpHandoff::until(1000002,2)==5000002);
    assert(WarpHandoff::until(2750002,2)==5000002);
    assert(WarpHandoff::until(5000001,2)==5000002);
    assert(!WarpHandoff::until(5000002,2));
#else
    assert(WarpHandoff::until(2,2)==2000002);
    assert(WarpHandoff::until(750002,2)==2750002);
    assert(WarpHandoff::until(2750001,2)==2750002);
    assert(!WarpHandoff::until(2750002,2));
#endif
    hxp::now=999900000;
    assert(h.yieldIfDue(&mutex)==WarpHandoff::Skipped);
    h.arm(999300000);
    assert(h.yieldIfDue(&mutex)==WarpHandoff::Posted);
    assert(h.yieldIfDue(&mutex)==WarpHandoff::Skipped);
    auto s=h.resetStats();
    assert(calls==2 && s.waits==1 && s.timeouts==0 && s.worst==200000);
    hxp::now=999900000;
    timeout=true;
    h.arm(999300000);
    assert(h.yieldIfDue(&mutex)==WarpHandoff::Timeout);
    s=h.resetStats();
    assert(s.waits==1 && s.timeouts==1);
    h.complete();
    h.yieldIfDue(&mutex);
    assert(!h.resetStats().waits);
}
