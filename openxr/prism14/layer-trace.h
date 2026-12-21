// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <openxr/openxr.h>

// Optional test-only submission trace. One bit per distinct composition
// of up to 16 layers. No per-frame heap, user handles or frame data.
struct PacificLayerTrace {
    uint64_t seen[(20349+63)/64]; // C(16+5,5) layer count vectors.

    static unsigned rank(const unsigned (&counts)[5]) {
        // Cumulative counts + index are five strictly increasing integers
        // drawn from [0,20]. Rank this combination in colex order.
        unsigned index=0,sum=0;
        for(unsigned i=0;i<5;++i) {
            sum+=counts[i];
            unsigned n=sum+i,binomial=1;
            for(unsigned k=0;k<=i;++k)binomial=binomial*(n-k)/(k+1);
            index+=binomial;
        }
        return index;
    }

    void submitted(const XrFrameEndInfo *frame) {
        if(frame->layerCount>16)return;
        unsigned counts[5]{};
        for(unsigned i=0;i<frame->layerCount;++i) {
            switch(frame->layers[i]->type) {
                case XR_TYPE_COMPOSITION_LAYER_PROJECTION: ++counts[0];break;
                case XR_TYPE_COMPOSITION_LAYER_QUAD: ++counts[1];break;
                case XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR: ++counts[2];break;
                case XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR: ++counts[3];break;
                case XR_TYPE_COMPOSITION_LAYER_CUBE_KHR: ++counts[4];break;
                default:return;
            }
        }
        auto i=rank(counts);
        uint64_t bit=uint64_t(1)<<(i%64);
        if(!(__atomic_fetch_or(&seen[i/64],bit,__ATOMIC_RELAXED)&bit))
            LOG("XR_LAYER_TRACE submitted=%u projection=%u quad=%u cylinder=%u equirect2=%u cube=%u",
                frame->layerCount,counts[0],counts[1],counts[2],counts[3],counts[4]);
    }
};
