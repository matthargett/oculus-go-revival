// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <time.h>

namespace prism {
struct Rate {
    // Successful projection submits only. Frame intervals include the wait,
    // client work and runtime handling. They cannot measure panel scans.
    static constexpr int window=24;
    int n=0, frame=0;
    int64_t prev=0, elapsed=0, times[window]{};

    void record(int64_t now) {
        auto delta=now-prev;
        prev=now;
        if (++frame<=12 || delta<=0) return;
        elapsed+=delta;
        int i=n++;
        while (i>0 && times[i-1]>delta) {
            times[i]=times[i-1];
            --i;
        }
        times[i]=delta;
        if (n==window) {
            LOG("XR_CLIENT n=%d frame=%d ns=%lld elapsed_ns=%lld fps=%.3f median_us=%lld p95_us=%lld max_us=%lld",
                n, frame, (long long)now, (long long)elapsed, window*1.e9/elapsed,
                (long long)((times[11]+times[12])/2000), (long long)(times[22]/1000),
                (long long)(times[23]/1000));
            n=0; elapsed=0;
        }
    }
    void end(bool submitted) {
        timespec t;
        if (!submitted || clock_gettime(CLOCK_MONOTONIC,&t)) { *this={}; return; }
        record(int64_t(t.tv_sec)*1000000000+t.tv_nsec);
    }
};
}
