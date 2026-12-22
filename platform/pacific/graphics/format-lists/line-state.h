// SPDX-License-Identifier: Apache-2.0
// Isolated experiment with A5xx GRAS_SU_CNTL.LINE_MODE.
#pragma once
#include "provoking-state.h"
namespace pacific_pc {
constexpr uint32_t rectangularBit=1u<<13;
struct LinePlan {
    Address mirror{}, payload[2]{};
    unsigned count{};
    uint32_t word{};
    uint32_t encodedSamples{};
    Address dest[3][3]{};
    void commit() const {
        uint32_t value=word&~rectangularBit;
        memcpy(reinterpret_cast<void *>(mirror),&value,sizeof(value));
        for(unsigned i=0;i<count;++i)
            memcpy(reinterpret_cast<void *>(payload[i]),&value,sizeof(value));
        if(encodedSamples) {
            const uint32_t disabled=encodedSamples|4u;
            for(unsigned j=0;j<3;++j)
                for(unsigned i=0;i<=count;++i)
                    memcpy(reinterpret_cast<void *>(dest[j][i]),&disabled,sizeof(disabled));
        }
        std::atomic_thread_fence(std::memory_order_release);
    }
};
// Only inspect after the complete pipeline packet and allocation check.
// The list is duplicated in the optional second stream.
static unsigned inspectLine(Address p,const Plan &pc,LinePlan &out,unsigned samples=1) {
    LinePlan draft{};
    draft.count=pc.count;
    draft.mirror=p+0x568;
    draft.word=load<uint32_t>(draft.mirror,0);
    if(!(draft.word&rectangularBit)) return 1;
    // Preserve attachment samples and raster sample count. For actual
    // Bresenham line topologies, disable fractional sample coverage in
    // GRAS_SC_DEST, TPL1_TP_DEST and RB_DEST on each stream together.
    if(samples!=1 && samples!=2 && samples!=4) return 6;
    draft.encodedSamples=samples>>1;
    for(unsigned i=0;i<draft.count;++i) {
        Address stream=pc.payload[i]-28;
        auto bytes=uint64_t(load<uint32_t>(p,i?0xbf0:0xab8))*4;
        if(bytes<0x40) return 2;
        size_t offset=load<uint32_t>(stream,0x20)==0x48e7c083?0x30:0x20;
        if(bytes<offset+0x20) return 3;
        auto list=stream+offset;
        if(load<uint32_t>(list,0)!=0x70dc001c || load<uint32_t>(list,4)!=0xe000 ||
           load<uint32_t>(list,12)!=0xe005 || load<uint32_t>(list,20)!=0xe090 ||
           load<uint32_t>(list,28)!=0xe0a2) return 4;
        if(load<uint32_t>(list,24)!=draft.word) return 5;
        draft.payload[i]=list+24;
        if(draft.encodedSamples) {
            if(bytes<offset+0xa8) return 7;
            if(load<uint32_t>(list,0x24)!=0xe0a3 || load<uint32_t>(list,0x44)!=0xe704 ||
               load<uint32_t>(list,0x4c)!=0xe705 || load<uint32_t>(list,0x90)!=0x48e14285) return 8;
            constexpr unsigned src[]={0x20,0x48,0x94};
            constexpr unsigned dst[]={0x28,0x50,0x98};
            constexpr unsigned cpu[]={0x564,0x5dc,0x5e4};
            for(unsigned j=0;j<3;++j) {
                if(load<uint32_t>(list,src[j])!=draft.encodedSamples ||
                   load<uint32_t>(list,dst[j])!=draft.encodedSamples ||
                   load<uint32_t>(p,cpu[j])!=draft.encodedSamples) return 9+j;
                draft.dest[j][0]=p+cpu[j];
                draft.dest[j][i+1]=list+dst[j];
            }
        }
    }
    out=draft;
    return 0;
}
}
