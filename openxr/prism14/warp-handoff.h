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
    static int64_t until(int64_t now,int64_t target) {
        if(target<=0 || now<target || now-target>=2750000)return 0;
        return now-target<750000 ? now+2000000 : target+2750000;
    }
    enum Outcome { Skipped, Posted, Timeout };
    Outcome yieldIfDue(pthread_mutex_t *lock) {
        auto ticket=__atomic_load_n(&due,__ATOMIC_ACQUIRE);
        if(!ticket)return Skipped;
        auto start=hxp::nowNs();
        auto limit=until(start,ticket);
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
