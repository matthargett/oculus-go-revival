// SPDX-License-Identifier: GPL-3.0-only
// Debug-only client of Lineage 21's private AArch64 system/window.h ABI.
// No dependencies on unexported libgui functions. Frame history is queried
// on the single window producer thread, six swaps behind the current post.
#pragma once
#include <android/api-level.h>
#include <stdint.h>
#include <string.h>
#if PACIFIC_WARP_DRAIN
#include "warp-drain.h"
#include "drain-check.h"
#endif
namespace frame_history {
struct History {
    ANativeWindow *window{};
    int (*perform)(ANativeWindow*,int,...){};
    bool present{};
#if PACIFIC_WARP_DRAIN
    WarpDrain drain;
#endif
    unsigned slot{};
    struct Frame { uint64_t id,pair; int64_t pub,start,late,done,deadline,latency; } ring[6]{};
    void open(ANativeWindow* w) {
        if(!w || sizeof(void*)!=8 || android_get_device_api_level()!=34)return;
        // 56-byte native base, 20 bytes of attributes plus alignment,
        // four OEM slots, four legacy hooks, query and perform.
        uint32_t header[2];memcpy(header,w,sizeof(header));
        if(header[0]!=0x5f776e64 || header[1]!=192){LOG("XR_HISTORY unsupported magic=%x size=%u",header[0],header[1]);return;}
        int (*query)(const ANativeWindow*,int,int*)=nullptr;
        memcpy(&query,(const char*)w+144,8);
        memcpy(&perform,(const char*)w+152,8);
        int flag=0;
        if(!query || !perform || perform(w,25,1)){LOG("XR_HISTORY unavailable");return;}
        present=!query(w,18,&flag) && flag;
        window=w;
        LOG("XR_HISTORY window=%u present=%d",header[1],int(present));
    }
    Frame begin(uint64_t pair,int64_t pub,int64_t start) {
        Frame f{};f.pair=pair;f.pub=pub;f.start=start;
        if(window && perform(window,24,&f.id))f.id=0;
        return f;
    }
    void record(Frame current,int64_t late,int64_t done) {
        if(!window)return;
        current.late=late;current.done=done;
        int64_t interval=0;
        perform(window,26,&current.deadline,&interval,&current.latency);
        Frame f=ring[slot];
        ring[slot]=current;slot=(slot+1)%6;
        if(!f.id)return;
        int64_t t[9]={};
        int rc=perform(window,27,f.id,t,t+1,t+2,t+3,t+4,t+5,present?t+6:static_cast<int64_t*>(nullptr),t+7,t+8);
#if PACIFIC_WARP_DRAIN
        drain.observe(f.id,f.late,f.done,rc,t[1],t[2],t[6]);
#endif
        LOG("XR_HISTORY row %llu %llu %lld %lld %lld %lld %lld %lld %d %lld %lld %lld %lld %lld %lld %lld %lld %lld",
            (unsigned long long)f.id,(unsigned long long)f.pair,(long long)f.pub,(long long)f.start,
            (long long)f.late,(long long)f.done,(long long)f.deadline,(long long)f.latency,rc,
            (long long)t[0],(long long)t[1],(long long)t[2],(long long)t[3],(long long)t[4],
            (long long)t[5],(long long)t[6],(long long)t[7],(long long)t[8]);
    }
    ~History(){if(window)perform(window,25,0);}
};
}
