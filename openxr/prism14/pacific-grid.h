// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <errno.h>
#include <stdint.h>
#include <time.h>

// Match the measured Pacific panel period. A shared monotonic epoch keeps
// producer work out of the warp submission window. An optional one-shot Choreographer
// timestamp sets their common phase relative to expected panel presentation.
namespace pacific_grid {
constexpr int64_t scan=13903800;
constexpr int64_t app=2*scan;
constexpr int64_t offset=700000;

inline bool active(float hz) {
#if PACIFIC_GRID
    return hz>=71.8f && hz<=72.2f;
#else
    (void)hz;
    return false;
#endif
}

#if PACIFIC_GRID_ANCHOR
#ifndef PACIFIC_GRID_LEAD_NS
#define PACIFIC_GRID_LEAD_NS 9000000
#endif
constexpr int64_t lead=PACIFIC_GRID_LEAD_NS;
static_assert(lead>=0 && lead<scan,"Phase lead must be less than one scan");

// C++17 inline variable shared by display.cpp and the generated adapter.
// Only the warp worker writes it, once at startup. A producer already asleep
// during calibration starts using the new phase on its next xrWaitFrame.
inline int64_t sharedPhase;
inline int64_t phaseNs() {
    return __atomic_load_n(&sharedPhase,__ATOMIC_ACQUIRE);
}
inline bool anchor(int64_t now,int64_t stamp) {
    const bool valid=stamp>0 && stamp>=now-scan && stamp<=now+6*scan;
    const int64_t phase=valid?(stamp%scan+scan-lead)%scan:0;
    __atomic_store_n(&sharedPhase,phase,__ATOMIC_RELEASE);
    return valid;
}
#endif

// Keep the previous slot if only a little late. After a stall, skip stale
// slots and keep at least half a period between actual starts. No accumulated
// drift, no attempts to repay a backlog with several immediate frames.
inline int64_t next(int64_t now,int64_t last,int64_t step,int64_t phase) {
#if PACIFIC_GRID_ANCHOR
    phase=(phase+phaseNs())%step;
#endif
    int64_t earliest=now;
    if(last) {
        earliest-=step/4;
        if(earliest<last+step/2)earliest=last+step/2;
    }
    if(earliest<=phase)return phase;
    return phase+(earliest-phase+step-1)/step*step;
}
#ifdef TIMER_ABSTIME
inline void sleepTo(int64_t when) {
    timespec t{time_t(when/1000000000),long(when%1000000000)};
    while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,nullptr)==EINTR){}
}
#endif
}
