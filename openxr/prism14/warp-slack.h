// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
namespace warp_slack {
// Only the opposite scan from the producer. Return an absolute time, so
// scheduling delay consumes the budget rather than moving the deadline.
inline int64_t target(int64_t slot,int64_t phase,int64_t scan,int64_t now,
                      int64_t publish,uint64_t previous,uint64_t current) {
    if(scan!=13903800 || slot<=0 || phase<0 || phase>=scan ||
       (slot-phase)%(scan*2)!=scan || !previous || current<=previous ||
       current-previous!=1 || now<slot || now-slot>=1000000 ||
       publish<=0 || slot-publish<8000000 || slot-publish>13000000)return 0;
    return slot+1250000;
}
}
