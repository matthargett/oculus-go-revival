// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <time.h>

// One producer and one warp worker. Only arm() runs outside their lock.
// The worker holds the queue lock while completing a ticket. The producer
// temporarily releases that lock and never waits after reserving the queue.
struct WarpHandoff {
    pthread_cond_t posted=PTHREAD_COND_INITIALIZER;
    int64_t due{};
    struct Stats { unsigned waits,timeouts; int64_t worst; } stats{};
    Stats resetStats() { auto value=stats;stats={};return value; }
    void arm(int64_t time) { __atomic_store_n(&due,time,__ATOMIC_RELEASE); }
    void complete() {
        arm(0);
        pthread_cond_signal(&posted);
    }
    static int64_t until(int64_t now,int64_t target,int64_t blocked=0) {
#if PACIFIC_WARP_SLOW_GATE
        // Off-phase producers leaving a long present can still jump
        // the next warp even if their acquire narrowly precedes it.
        if(blocked>=5000000 && target>0 && now<target && now>=target-4500000)
            return now<target-500000 ? now+5500000 : target+5000000;
#else
        (void)blocked;
#endif
#if PACIFIC_WARP_GRACE
        // Leave time for the due warp to finish dequeueing and reacquire
        // the lock. A spurious wake never extends either deadline.
        constexpr int64_t cap=5000000, budget=4000000;
#else
        constexpr int64_t cap=2750000, budget=2000000;
#endif
#if PACIFIC_WARP_EARLY
        // Catch an off-phase producer emerging from a late present just
        // before the next warp. Never extend the actual wait budget.
        if(target<=0 || now<target-2500000 || now-target>=cap)return 0;
#else
        if(target<=0 || now<target || now-target>=cap)return 0;
#endif
        return now-target<cap-budget ? now+budget : target+cap;
    }
    enum Outcome { Skipped, Posted, Timeout };
    Outcome yieldIfDue(pthread_mutex_t *lock,int64_t blocked=0) {
        auto ticket=__atomic_load_n(&due,__ATOMIC_ACQUIRE);
        if(!ticket)return Skipped;
        auto start=hxp::nowNs();
        auto limit=until(start,ticket,blocked);
        if(!limit)return Skipped;
        timespec ts{time_t(limit/1000000000),long(limit%1000000000)};
        auto result=Posted;
        ++stats.waits;
        while(__atomic_load_n(&due,__ATOMIC_ACQUIRE)==ticket) {
            if(pthread_cond_clockwait(&posted,lock,CLOCK_MONOTONIC,&ts)) {
                result=Timeout;
                ++stats.timeouts;
                break;
            }
        }
        auto delay=hxp::nowNs()-start;
        if(delay>stats.worst)stats.worst=delay;
        return result;
    }
};
