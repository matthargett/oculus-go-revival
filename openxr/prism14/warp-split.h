// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// All accesses under the queue lock. Both current images stay reserved.
// A successful loan lets one worker post the previous *complete* pair.
static_assert(PACIFIC_SPLIT_US==4500 || PACIFIC_SPLIT_US==9500);
struct WarpLoan {
    static constexpr int64_t ahead=PACIFIC_SPLIT_US==4500?6000000:10000000;
    bool offered{},posted{};
    unsigned granted{},skipped{},timeouts{};
    int64_t limit(int64_t now,int64_t target) const {
        if(target<=0 || target-now>ahead || now-target>=3000000)return 0;
        return target+3000000;
    }
    bool available(unsigned owners) const {return owners==0 || (owners==2 && offered);}
    void finish(bool ok) {
        if(offered){posted=ok;offered=false;}
    }
};
