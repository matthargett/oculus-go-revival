// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cstdint>

// ISO BMFF AVC samples use the length size from avcC. Only discard access
// units composed entirely of non-reference, non-IDR slices. Preserve SEI,
// parameter sets, malformed input, any reference NAL and all other units.
static bool disposable(const uint8_t *data,int bytes,int lengthSize){
    if(!data||lengthSize<1||lengthSize>4||lengthSize==3||bytes<=0)return false;
    while(bytes>0){
        if(bytes<lengthSize)return false;
        uint32_t size=0;
        for(int j=0;j<lengthSize;++j)size=(size<<8)|*data++;
        bytes-=lengthSize;
        if(size<2||size>static_cast<uint32_t>(bytes)||data[0]!=0x01)return false;
        data+=size;
        bytes-=static_cast<int>(size);
    }
    return true;
}
