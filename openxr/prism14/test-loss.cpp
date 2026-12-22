// SPDX-License-Identifier: GPL-3.0-only
#include "loss.h"
#include <assert.h>
int main() {
    warp::Visibility v{};
    for(int i=1;i<=100;++i)assert(v.update(i*10000000LL,false,false)==1);
    for(int i=101;i<=115;++i)assert(v.update(i*10000000LL,false,true)==1);
    assert(v.update(1160000000,true,true)==1);
    for(int i=117;i<=160;++i)v.update(i*10000000LL,false,true);
    assert(v.gain==0);
    assert(v.update(1610000000,true,true)>.04f && v.gain<.06f);
    for(int i=162;i<=185;++i)v.update(i*10000000LL,true,true);
    assert(v.gain==1);
}
