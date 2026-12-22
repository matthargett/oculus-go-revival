// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
namespace audit {
constexpr int W=1280,H=1440,N=W*H,Bytes=4*N*sizeof(uint32_t);

struct Eye {
    uint32_t hash=2166136261u,mismatches=0,lit=0,source=2166136261u;
    uint64_t error=0,swappedError=0;
};
struct Report {
    Eye eye[2];
    uint32_t distinct=0;
    bool pass() const {
        for(auto &e:eye) if(e.lit<=N/2 || e.error>=e.swappedError || e.mismatches) return false;
        return distinct>N/1000;
    }
};
inline bool fits(int w,int h) { return (w==2*W && h==H) || (w==H && h==2*W); }
inline uint32_t rgbDistance(uint32_t x,uint32_t y) {
    uint32_t d=0;
    for(int c=0;c<3;++c) {
        int t=int(x&255)-int(y&255);
        d+=t<0?-t:t;
        x>>=8;y>>=8;
    }
    return d;
}
// Data: two complete RGBA8 swapchain images followed by one complete window.
// Match every RGB channel in canonical upright, top-left-origin eye order.
// In portrait, screen(x,y) = eye(y % W, H-1-x), eye index = y / W.
inline Report compare(const uint32_t *data,bool portrait,bool bottomUp,bool bgra) {
    Report r;
    for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
        int index=(bottomUp?H-1-y:y)*W+x;
        uint32_t a[2]={data[index]&0xffffff,data[N+index]&0xffffff};
        r.distinct+=a[0]!=a[1];
        for(int e=0;e<2;++e) {
            int sx=portrait?H-1-y:x+W*e,sy=portrait?x+W*e:y;
            if(bottomUp)sy=(portrait?2*W:H)-1-sy;
            uint32_t rgb=data[2*N+sy*(portrait?H:2*W)+sx]&0xffffff;
            if(bgra)rgb=((rgb&0xff)<<16) | (rgb&0xff00) | (rgb>>16);
            auto &eye=r.eye[e];
            eye.lit+=a[e]!=0;
            eye.source=(eye.source^a[e])*16777619u;
            eye.hash=(eye.hash^rgb)*16777619u;
            eye.mismatches+=a[e]!=rgb;
            eye.error+=rgbDistance(a[e],rgb);
            eye.swappedError+=rgbDistance(a[1-e],rgb);
        }
    }
    return r;
}
#ifdef LOG
#ifdef PACIFIC_WARP_AUDIT
static inline void checkWarp(const uint32_t*,int,int,bool,bool,const float*);
#endif
inline void log(const uint32_t *data,int w,int h,bool gl,bool bgra) {
#ifdef PACIFIC_WARP_AUDIT
    auto l=warp::rotation(0),r=warp::rotation(1);
    const float xyzw[]={l.x,l.y,l.z,l.w,r.x,r.y,r.z,r.w};
    if(warp::gain()!=1) {ERR("XR_WARP_RGB non-unit gain");return;}
    checkWarp(data,w,h,gl,bgra,xyzw);
#else
    auto r=compare(data,w<h,gl,bgra);
    auto &a=r.eye[0],&b=r.eye[1];
    LOG("XR_RGB %s %s window=%dx%d eyes=1280x1440x2 released=%08x/%08x presentedBuffer=%08x/%08x mismatch=%u/%u total=%d",
        gl?"GLES":"Vulkan",r.pass()?"PASS":"FAIL",w,h,a.source,b.source,a.hash,b.hash,a.mismatches,b.mismatches,2*N);
    LOG("XR_RGB lit=%u/%u distinct=%u ownMAE=%.6f/%.6f swappedMAE=%.6f/%.6f",
        a.lit,b.lit,r.distinct,a.error/(3.*N),b.error/(3.*N),a.swappedError/(3.*N),b.swappedError/(3.*N));
#endif
}
#endif
} // namespace audit
#ifdef PACIFIC_WARP_AUDIT
#include "audit-warp.h"
#endif
