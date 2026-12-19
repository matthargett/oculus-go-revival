// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
namespace warp {
// A single late sample clears TRACKED immediately. Only a sustained loss
// should dim the display. Paired eyes always use the same brightness.
struct Visibility {
    int64_t last,missing;
    float gain;
    float update(int64_t now,bool valid,bool fade) {
        if(!last)gain=1;
        if(valid || !fade)missing=0;
        else if(!missing)missing=now;
        float step=last ? float(now-last)/200000000.f : 0.f;
        last=now;
        if(!fade)gain=1;
        else if(!missing)gain+=step;
        else if(now-missing>150000000) gain-=step;
        if(gain<0)gain=0;
        if(gain>1)gain=1;
        return gain;
    }
};
}
