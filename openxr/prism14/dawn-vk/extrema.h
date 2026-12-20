// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace prism::extrema {
// Private Prism diagnostic on little-endian ARM64. Input is already
// validated SPIR-V from the pinned Tint backend. Never edit its memory.
// Keep the module unchanged on unfamiliar or inconsistent structure.
struct Edit {
    std::vector<uint32_t> words;
    unsigned mins{},maxes{},clamps{};
    bool fragment{};
    bool prepare(const uint32_t *src,size_t count) {
        words.clear();
        mins=maxes=clamps=0;
        fragment=false;
        if(!src || count<5 || count>(1u<<20) || src[0]!=0x07230203u ||
           !src[3] || src[4])return false;
        uint32_t glsl=0;
        constexpr char name[]="GLSL.std.450";
        for(size_t i=5;i<count;){
            const auto *p=src+i;
            uint32_t n=p[0]>>16,op=p[0]&65535;
            if(!n || n>count-i)return false;
            if(op==11 && n==6 && !std::memcmp(p+2,name,sizeof(name))) {
                if(!p[1] || p[1]>=src[3] || glsl)return false;
                glsl=p[1];
            }
            if(op==15) {
                if(fragment || n<4 || p[1]!=4)return false;
                fragment=true;
            }
            if(op==12){
                if(n<5)return false;
                if(glsl && p[3]==glsl && p[4]>=79 && p[4]<=81) {
                    if(!fragment || n!=(p[4]==81 ? 8u : 7u))return false;
                    if(words.empty())words.assign(src,src+count);
                    // NMin, NMax, NClamp -> FMin, FMax, FClamp.
                    // The NaN rules can differ, including for zero divisors.
                    switch(p[4]){
                        case 79: words[i+4]=37; ++mins; break;
                        case 80: words[i+4]=40; ++maxes; break;
                        case 81: words[i+4]=43; ++clamps; break;
                    }
                }
            }
            i+=n;
        }
        return fragment && !words.empty();
    }
};
}
