// SPDX-License-Identifier: GPL-3.0-only
// Include at the end of audit.h only in diagnostic builds. Input layout
// matches audit::compare. Requires full-eye subimages, UNORM and gain 1.
#pragma once
#include "build/lens.h"

namespace audit {
namespace reprojection {
struct Stats {
    uint32_t released=2166136261u, window=2166136261u, lit=0, visible=0;
    uint32_t samples=0, own=0, swapped=0, above8=0;
    double mae() const { return own/(3.*samples); }
    double wrong() const { return swapped/(3.*samples); }
    bool pass() const {
        return lit>N/2 && visible>N/2 && samples==N/25 &&
               own<swapped && own<6*samples && above8*100<3*samples;
    }
};
inline int distance(int a,int b) { return a>b?a-b:b-a; }

// Linear clamp-to-edge in top-left pixel coordinates. Interpolate before
// rounding to an 8-bit code. GL readback stores both images bottom up.
inline int sample(const uint32_t *eye,int shift,bool gl,float x,float y) {
    x=x<0?0:x>W-1?W-1:x;
    y=y<0?0:y>H-1?H-1:y;
    int x0=int(x),y0=int(y);
    int x1=x0<W-1?x0+1:x0, y1=y0<H-1?y0+1:y0;
    auto row=[&](int j){
        const uint32_t *p=eye+(gl?H-1-j:j)*W;
        int a=(p[x0]>>shift)&255, b=(p[x1]>>shift)&255;
        return a+(x-x0)*(b-a);
    };
    float top=row(y0);
    return int(.5f+top+(y-y0)*(row(y1)-top));
}

// Direct ray rotation after interpolating tangents. This reference also
// checks the optional vertex projection approximation in the fast path.
inline void pixel(Stats &s,const uint32_t *data,int e,bool gl,const float *q,
                  int x,int y,uint32_t actual) {
    auto mesh=optics::mesh[e];
    int a=y/45*33+x/40, b=a+1, c=a+33;
    float u=(x%40+.5f)/40, v=(y%45+.5f)/45;
    if(u+v>1) { a+=34; b=a-1; c=a-33; u=1-u; v=1-v; }
    auto channel=[&](int i,int k) {
        return k==0?mesh[i].red:k==1?mesh[i].green:mesh[i].blue;
    };
    ++s.samples;
    for(int k=0;k<3;++k) {
        auto t=[&](int axis) {
            return (1-u-v)*channel(a,k)[axis]+u*channel(b,k)[axis]+v*channel(c,k)[axis];
        };
        // OpenXR direction (tx,-ty,-1), then q * direction * inverse(q).
        float X=t(0), Y=-t(1);
        float dx=2*(-q[1]-q[2]*Y),dy=2*(q[2]*X+q[0]),dz=2*(q[0]*Y-q[1]*X);
        float rx=X+q[3]*dx+q[1]*dz-q[2]*dy;
        float ry=Y+q[3]*dy+q[2]*dx-q[0]*dz;
        float depth=1-q[3]*dz-q[0]*dy+q[1]*dx;
        int target=(actual>>(8*k))&255, own=0, wrong=0;
        if(depth>0 && rx>=-depth && rx<=depth && ry>=-depth && ry<=depth) {
            float sx=(1+rx/depth)*(W*.5f)-.5f, sy=(1-ry/depth)*(H*.5f)-.5f;
            own=sample(data+e*N,8*k,gl,sx,sy);
            wrong=sample(data+(1-e)*N,8*k,gl,sx,sy);
        }
        int d=distance(target,own);
        s.own+=d;
        s.swapped+=distance(target,wrong);
        s.above8+=d>8;
    }
}
} // namespace reprojection

static inline void checkWarp(const uint32_t *data,int w,int h,bool gl,bool bgra,const float *quats) {
    if(!data || !quats || !fits(w,h)) { LOG("XR_WARP_RGB FAIL bad inputs"); return; }
    reprojection::Stats s[2];
    uint32_t distinct=0;
    bool valid=true;
    for(int e=0;e<2;++e) {
        const float *q=quats+4*e;
        float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
        valid=valid && n>.999f && n<1.001f;
    }
    if(!valid) { LOG("XR_WARP_RGB FAIL invalid pose"); return; }
    for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
        int index=(gl?H-1-y:y)*W+x;
        distinct+=((data[index]^data[N+index])&0xffffff)!=0;
        for(int e=0;e<2;++e) {
            int sx=w<h?H-1-y:x+W*e, sy=w<h?x+W*e:y;
            if(gl) sy=h-1-sy;
            uint32_t from=data[index+e*N]&0xffffff;
            uint32_t to=data[2*N+sy*w+sx]&0xffffff;
            if(bgra) to=((to&255)<<16)|(to&0xff00)|(to>>16);
            auto &r=s[e];
            r.released=(r.released^from)*16777619u;
            r.window=(r.window^to)*16777619u;
            r.lit+=from!=0;
            r.visible+=to!=0;
            if(x%5==2 && y%5==2)
                reprojection::pixel(r,data,e,gl,quats+4*e,x,y,to);
        }
    }
    auto &a=s[0],&b=s[1];
    bool ok=distinct>N/1000 && a.pass() && b.pass();
    LOG("XR_WARP_RGB %s %s window=%dx%d released=%08x/%08x presentedBuffer=%08x/%08x distinct=%u",
        gl?"GLES":"Vulkan",ok?"PASS":"FAIL",w,h,a.released,b.released,a.window,b.window,distinct);
    LOG("XR_WARP_RGB lit=%u/%u visible=%u/%u samples=%u/%u ownMAE=%.6f/%.6f swappedMAE=%.6f/%.6f channelsGt8=%u/%u",
        a.lit,b.lit,a.visible,b.visible,a.samples,b.samples,a.mae(),b.mae(),a.wrong(),b.wrong(),a.above8,b.above8);
}
} // namespace audit
