// SPDX-License-Identifier: GPL-3.0-only
#include <cassert>
#include <cstdio>
#include "audit.h"
using namespace audit;
static uint32_t data[4*N];
static void fixture(bool vertical,bool flip,bool bgra) {
    int w=vertical?H:2*W,h=vertical?2*W:H;
    assert(fits(w,h));
    for(int i=0;i<4*N;++i)data[i]=0;
    for(int e=0;e<2;++e) for(int y=0;y<H;++y) for(int x=0;x<W;++x) {
        uint32_t a=((y%255+1)<<16 | ((y^x)&255)<<8 | (x+e*123)%255);
        data[e*N+y*W+x]=a;
        int sx=x+e*W,sy=y;
        if(vertical) {
            sx=flip?y:H-1-y;
            sy=flip?2*W-1-(x+e*W):x+e*W;
        }
        if(bgra) a=(a>>16)|((a&255)<<16)|(a&0xff00);
        data[2*N+sy*w+sx]=a|0xff000000u;
    }
    Report ok=compare(data,vertical,flip,bgra);
    assert(ok.pass() && ok.distinct==N);
    for(auto &e:ok.eye)assert(e.hash==e.source && !e.error && e.lit==N);
    data[4*N-1]^=1;
    auto err=compare(data,vertical,flip,bgra);
    assert(!err.pass() && err.eye[0].mismatches+err.eye[1].mismatches==1);
    data[4*N-1]^=1;
    for(int i=0;i<N;++i){uint32_t x=data[i];data[i]=data[N+i];data[N+i]=x;}
    auto swapped=compare(data,vertical,flip,bgra);
    assert(!swapped.pass() && !swapped.eye[0].swappedError && !swapped.eye[1].swappedError);
}
int main() {
    assert(!fits(1280,1440) && !fits(2560,1400));
    assert(!compare(data,false,false,false).pass());
    for(int i=0;i<8;++i)fixture(i&1,i&2,i&4);
    puts("RGB checks passed: 8 layouts, single-bit mismatch, eye swap, blank and bad dimensions.");
}
