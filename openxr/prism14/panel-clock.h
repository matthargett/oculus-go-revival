// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pacific-grid.h"
#if defined(__ANDROID__) && __ANDROID_API__ >= 33
#include <android/choreographer.h>
#include <android/looper.h>
#endif

namespace pacific_grid {
#if defined(__ANDROID__) && __ANDROID_API__ >= 33
// A timeout may leave a callback pending. Never pass a pointer to the
// polling function's stack. The caller owns this dedicated warp thread.
static thread_local int64_t expected;
static void onVsync(const AChoreographerFrameCallbackData* data,void*) {
    expected=-1;
    if(!data)return;
    size_t count=AChoreographerFrameCallbackData_getFrameTimelinesLength(data);
    if(!count)return;
    size_t i=AChoreographerFrameCallbackData_getPreferredFrameTimelineIndex(data);
    if(i>=count)return;
    expected=AChoreographerFrameCallbackData_getFrameTimelineExpectedPresentationTimeNanos(data,i);
}
static int64_t clockNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
#endif

// Obtain a single preferred presentation timestamp before steady-state
// rendering. Do not pump an existing application looper or poll per frame.
static int64_t firstPresent() {
#if defined(__ANDROID__) && __ANDROID_API__ >= 33
    if(ALooper_forThread() || !ALooper_prepare(0))return 0;
    auto *choreographer=AChoreographer_getInstance();
    if(!choreographer)return 0;
    expected=0;
    const auto deadline=clockNs()+3*scan;
    AChoreographer_postVsyncCallback(choreographer,onVsync,nullptr);
    while(!expected) {
        int64_t left=deadline-clockNs();
        if(left<=0)break;
        int r=ALooper_pollOnce(int((left+999999)/1000000),nullptr,nullptr,nullptr);
        if(r==ALOOPER_POLL_ERROR || r==ALOOPER_POLL_TIMEOUT)break;
    }
    return expected;
#else
    return 0;
#endif
}
}
