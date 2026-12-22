// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <errno.h>
#include <stdint.h>
#if PACIFIC_PUBLISH_GUARD && defined(__ANDROID__)
#include <android/log.h>
#endif
#include <time.h>

// Match the measured Pacific panel period. A shared monotonic epoch keeps
// producer work out of the warp submission window. An optional one-shot Choreographer
// timestamp sets their common phase relative to expected panel presentation.
namespace pacific_grid {
constexpr int64_t scan=13903800;
constexpr int64_t app=2*scan;
#if PACIFIC_WARP_SPLIT
// Leave the first pass a head start over the repeat of the old pair.
constexpr int64_t offset=app-PACIFIC_SPLIT_US*1000LL;
#else
constexpr int64_t offset=700000;
#endif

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
// One GLES producer opportunity per physical scan. Keep the same
// offset from warp as the 2:1 schedule. No catch-up after a stall.
inline int64_t glProducer(int64_t now,int64_t last) {
#if PACIFIC_GL_ROLLING
    // Start aligned. A late browser callback already missed its slot.
    // Avoid an additional sleep to the following scan, with no catch-up.
    if(last) return now-last>=scan ? now : last+scan;
#endif
    return next(now,last,scan,offset);
}
#if PACIFIC_PUBLISH_GUARD
// A slow present can delay publication far beyond the preceding
// xrWaitFrame. Skip one producer slot if it would queue full scenes
// back-to-back. The warp worker stays on its original scan grid.
#if PACIFIC_SPLIT_SPACING
// Timestamp at entry to the optional yield *after* the scene submit.
// A successful warp is required. Reuse of an old timestamp is excluded
// by the last xrWaitFrame check, including after a skipped handoff.
inline int64_t lastScene;
inline void markScene(int64_t stamp) {
    __atomic_store_n(&lastScene,stamp,__ATOMIC_RELEASE);
}
inline bool tailOnly(int64_t last,int64_t first,int64_t publish,int64_t slot) {
    return last>0 && first>=last && first<publish && slot-publish>=4000000 &&
           slot-first>=21000000 && slot-first<=app;
}
#endif
inline int64_t lastPublication;
inline void publish(int64_t stamp) {
    __atomic_store_n(&lastPublication,stamp,__ATOMIC_RELEASE);
}
#endif
inline int64_t producer(int64_t now,int64_t last) {
    const auto slot=next(now,last,app,offset);
#if PACIFIC_PUBLISH_GUARD
    const auto previous=__atomic_load_n(&lastPublication,__ATOMIC_ACQUIRE);
    constexpr int64_t spacing=10000000;
    if(last && previous>=last && previous<=now &&
       now-previous<spacing && slot-previous<spacing) {
#if PACIFIC_SPLIT_SPACING
        const auto first=__atomic_load_n(&lastScene,__ATOMIC_ACQUIRE);
        if(tailOnly(last,first,previous,slot)) {
#ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO,"PacificXR",
                "XR_SPACING last=%lld first=%lld publish=%lld now=%lld slot=%lld",
                (long long)last,(long long)first,(long long)previous,(long long)now,(long long)slot);
#endif
            return slot;
        }
#endif
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_INFO,"PacificXR",
            "XR_GUARD publish=%lld now=%lld slot=%lld next=%lld",
            (long long)previous,(long long)now,(long long)slot,(long long)(slot+app));
#endif
        return slot+app;
    }
#endif
    return slot;
}
#ifdef TIMER_ABSTIME
inline void sleepTo(int64_t when) {
    timespec t{time_t(when/1000000000),long(when%1000000000)};
    while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,nullptr)==EINTR){}
}
#endif
}
