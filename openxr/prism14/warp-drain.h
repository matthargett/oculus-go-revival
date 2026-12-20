// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pacific-grid.h"

namespace frame_history {
// Recover a persistent third queued scan, keeping the normal two.
// A delayed history row alone cannot prove that a surplus remains.
// Reject discontinuities and impose a full cooldown after every attempt.
struct WarpDrain {
    static constexpr int64_t scan=pacific_grid::scan;
    uint64_t last{};
    int64_t latch{},shown{};
    unsigned streak{};
    uint64_t cooldown{};
    bool requireRecovery{};
    void observe(uint64_t id,int64_t pose,int64_t done,int rc,int64_t ready,
                 int64_t latched,int64_t presented) {

        if(rc || !id || pose<=0 || done<pose || ready<=0 || latched<=0 ||
           presented<=latched || done>=latched || ready>presented ||
           presented-pose>4*scan) {
            last=0;streak=0;
            return;
        }
        const auto dt=presented-shown;
        const bool steady=last && last+1==id && dt>scan-500000 && dt<scan+500000 &&
            latched-latch>scan-2000000 && latched-latch<scan+2000000;
        if(steady && presented-pose<35000000 && presented-pose>2*scan)
            requireRecovery=false;
        const bool early=presented-pose>3*scan &&
            latch-done>1500000 && latch-ready>1500000;
        streak=steady && early ? streak+1 : 0;
        last=id;latch=latched;shown=presented;
    }
    bool take(int64_t now,int64_t start,int64_t next,uint64_t id) {
        if(requireRecovery || last<144 || last<cooldown || streak<6 || id!=last+6 ||
           start<=0 || now<start || now-start>4000000 ||
           now-latch<3*scan || now-latch>4*scan ||
           now>=next || next-start<scan-1500000 || next-start>scan+1500000)
            return false;
        requireRecovery=true;
        cooldown=last+64;
        streak=0;
        return true;
    }
};
}
