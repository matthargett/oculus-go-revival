// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <stdint.h>
#ifdef __aarch64__
#include <arm_neon.h>
#endif

// For these exact ratios, every sample footprint contains two to four
// complete input pixels per axis. Both eye boundaries land on an exact
// source edge in Y and in both chroma planes.
namespace box {
#ifdef __aarch64__
template<int divisor>
static uint8x8_t round(uint16x8_t x) {
    // Rounded division by the compile-time denominator, exact for sums
    // from 0 through divisor*255 and divisor in {4,6,9,12,16}.
    x=vaddq_u16(x,vdupq_n_u16(divisor/2));
    constexpr int reciprocal=(65536+divisor-1)/divisor;
    auto lo=vmull_n_u16(vget_low_u16(x),reciprocal);
    auto hi=vmull_n_u16(vget_high_u16(x),reciprocal);
    return vmovn_u16(vcombine_u16(vshrn_n_u32(lo,16),vshrn_n_u32(hi,16)));
}

template<bool alternate>
static uint8x16x3_t row(const uint8_t *p){
    if(!alternate)return vld3q_u8(p);
    // Sloths scales 5:2. Read 48 consecutive bytes, use the first 40.
    // Out-of-table indices yield zero in lanes with a two-pixel footprint.
    const uint8x16_t i={0,2,5,7,10,12,15,17,20,22,25,27,30,32,35,37};
    const uint8x16_t k={255,4,255,9,255,14,255,19,255,24,255,29,255,34,255,39};
    uint8x16x3_t data={{vld1q_u8(p),vld1q_u8(p+16),vld1q_u8(p+32)}};
    return {{vqtbl3q_u8(data,i),vqtbl3q_u8(data,vaddq_u8(i,vdupq_n_u8(1))),vqtbl3q_u8(data,k)}};
}

template<bool alternate>
static void reduce(const uint8_t *p,int stride,bool extra,uint8_t *dst){
    uint16x8_t low=vdupq_n_u16(0),high=low;
    for(int y=0;y<(extra?3:2);y++){
        auto q=row<alternate>(p+y*stride);
        for(int c=0;c<3;c++){
            low=vaddw_u8(low,vget_low_u8(q.val[c]));
            high=vaddw_high_u8(high,q.val[c]);
        }
    }
    if(alternate){
        uint16x8_t a=vuzp1q_u16(low,high), b=vuzp2q_u16(low,high);
        auto result=vzip_u8(extra?round<6>(a):round<4>(a),extra?round<9>(b):round<6>(b));
        vst1q_u8(dst,vcombine_u8(result.val[0],result.val[1]));
    }else{
        vst1q_u8(dst,vcombine_u8(extra?round<9>(low):round<6>(low),
                                 extra?round<9>(high):round<6>(high)));
    }
}

static void reduce4(const uint8_t *p,int stride,int rows,uint8_t *dst){
    uint16x8_t low=vdupq_n_u16(0),high=low;
    for(int i=0;i<rows;++i){
        auto q=vld4q_u8(p+stride*i);
        for(int k=0;k<4;++k){
            low=vaddw_u8(low,vget_low_u8(q.val[k]));
            high=vaddw_high_u8(high,q.val[k]);
        }
    }
    vst1q_u8(dst,vcombine_u8(rows==4?round<16>(low):round<12>(low),
                             rows==4?round<16>(high):round<12>(high)));
}
#endif
template<bool vectorize>
static void resize(const uint8_t *src,int stride,int sw,int sh,uint8_t *out,int w,int h){
    int edge[1537];
    for(int i=0;i<=w;i++)edge[i]=i*sw/w;
    for(int y=0;y<h;y++){
        int start=y*sh/h;
        int rows=(y+1)*sh/h-start;
        bool extra=rows==3;
        const uint8_t *p=src+stride*start;
        for(int x=0;x<w;){
            int j=edge[x];
#ifdef __aarch64__
            if(vectorize&&x+16<=w&&edge[x+16]==j+64){
                reduce4(p+j,stride,rows,out);
                out+=16;
                x+=16;
                continue;
            }
            if(sw<=w*3&&vectorize&&x+16<=w&&j+48<=sw){
                if(sw*2==w*5&&!(x&1)){
                    reduce<true>(p+j,stride,extra,out);
                    out+=16;
                    x+=16;
                    continue;
                }
                if(edge[x+16]==j+48){
                    reduce<false>(p+j,stride,extra,out);
                    out+=16;
                    x+=16;
                    continue;
                }
            }
#endif
            if(sw>w*3){
                const int columns=edge[x+1]-j;
                int sum=0;
                for(int r=0;r<rows;r++){
                    const auto *line=p+stride*r+j;
                    sum+=line[0]+line[1]+line[2];
                    if(columns==4)sum+=line[3];
                }
                int area=rows*columns;
                *out++=(sum+area/2)/area;
                ++x;
                continue;
            }
            int a=p[j]+p[j+1]+p[j+stride]+p[j+stride+1];
            if(extra)a+=p[j+2*stride]+p[j+2*stride+1];
            if(edge[x+1]-j==3){
                a+=p[j+2]+p[j+stride+2];
                if(extra)a+=p[j+2*stride+2];
                *out++=extra?(a+4)/9:(a+3)/6;
            }else *out++=extra?(a+3)/6:(a+2)/4;
            ++x;
        }
    }
}
}
