// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <time.h>

// Pacific's 72 Hz Monado mode. The measured warp submission is normally
// 6 ms before the client's predicted display time. Give the warp the
// first queue slot only when a short producer reaches this interval.
struct SubmitGuard {
    int64_t display, period, before, resume, after, submitted;
    unsigned considered, deferred, errors;

    static int64_t target(int64_t now, int64_t display, int64_t period) {
        if(now<=0 || display<=now || period<13600000 || period>14200000)return 0;
        const auto lead=display-now;
        if(lead<6000000 || lead>8100000)return 0;
        return display-5800000;
    }

    // At most one absolute sleep. Never retry on interruption or adjust
    // the display time, image ownership, semaphore, fence, or pose.
    template<class Clock, class Sleep> void defer(Clock clock,Sleep sleepUntil) {
        resume=0;
        if(!display)return;
        ++considered;
        before=clock();
        resume=target(before,display,period);
        if(!resume)return;
        ++deferred;
        const timespec ts{resume/1000000000LL,resume%1000000000LL};
        if(sleepUntil(&ts))++errors;
        after=clock();
    }
};
