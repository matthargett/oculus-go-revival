// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include <math.h>

namespace prism::full {
constexpr int W=1280, H=1440, N=W*H;
constexpr unsigned bytes=4*N*sizeof(uint32_t);
inline bool captured=false;

inline bool dimensions(int w,int h,int layers,int expected) {
    return w==W && h==H && layers==expected;
}

// Both eye poses may be synthesized from 3DoF. Check the signed baseline
// along the left eye's local X axis, even when the head is turned.
inline float separation(const Frame& f) {
    const float *q=f.rot[0], *l=f.eye[0], *r=f.eye[1];
    float x=1-2*(q[1]*q[1]+q[2]*q[2]);
    float y=2*(q[0]*q[1]+q[3]*q[2]);
    float z=2*(q[0]*q[2]-q[3]*q[1]);
    return x*(r[0]-l[0])+y*(r[1]-l[1])+z*(r[2]-l[2]);
}

struct Stats {
    uint32_t hash=2166136261u;
    int opaque=0,lit=0;
    void add(uint32_t v) {
        hash=(hash^v)*16777619u;
        opaque+=(v>>24)==255;
        lit+=(v&0xffffff)!=0;
    }
};

inline unsigned distance(uint32_t x,uint32_t y) {
    unsigned total=0;
    for(int i=0;i<3;++i) {
        int d=int(x&255)-int(y&255);
        total+=d<0?-d:d;
        x>>=8; y>>=8;
    }
    return total;
}

// Four complete tightly packed RGBA8 planes. Verify source and resolved
// stereo independently. Reject swapped, duplicated and materially altered eyes.
inline bool compare(const char *backend,const uint32_t *data) {
    Stats s[4];
    int different[2]={};
    uint64_t own[2]={},cross[2]={};
    for(int p=0;p<N;++p) {
        for(int i=0;i<4;++i) s[i].add(data[i*N+p]);
        different[0]+=data[p]!=data[N+p];
        different[1]+=data[2*N+p]!=data[3*N+p];
        for(int e=0;e<2;++e) {
            uint32_t v=data[(2+e)*N+p];
            own[e]+=distance(v,data[e*N+p]);
            cross[e]+=distance(v,data[(1-e)*N+p]);
        }
    }
    LOG("FULL_EYES backend=%s source=%dx%dx2 output=%dx%dx2 hashes=%08x/%08x->%08x/%08x diff=%d/%d",
        backend,W,H,W,H,s[0].hash,s[1].hash,s[2].hash,s[3].hash,different[0],different[1]);
    LOG("FULL_EYES lit=%d/%d/%d/%d opaque=%d/%d/%d/%d own_mae=%.5f/%.5f swapped_mae=%.5f/%.5f",
        s[0].lit,s[1].lit,s[2].lit,s[3].lit,s[0].opaque,s[1].opaque,s[2].opaque,s[3].opaque,
        own[0]/(3.*N),own[1]/(3.*N),cross[0]/(3.*N),cross[1]/(3.*N));
    for(auto &a:s) if(a.opaque!=N || a.lit<=N/2) return false;
    for(int i=0;i<2;++i) {
        if(different[i]<=N/1000 || own[i]>=cross[i] || own[i]>uint64_t(3*N)) return false;
    }
    return true;
}
} // namespace prism::full
