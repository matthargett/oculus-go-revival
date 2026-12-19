// SPDX-License-Identifier: GPL-3.0-only
#include "retire.h"
#include <assert.h>
static_assert(!warp::retired(1,1,3));
static_assert(!warp::retired(3,1,3));
static_assert(warp::retired(4,1,3));
static_assert(warp::retired(7,1,3));
static_assert(!warp::retired(0x100000000ULL,0xfffffffeULL,3));
static_assert(warp::retired(0x100000001ULL,0xfffffffeULL,3));
int main() {
    // Compare against the actual slot owner as app and warp rates diverge.
    uint64_t ring[3]{},lastRead[3]{};
    constexpr int repeats[]={1,3,2,6,1,4,2,1};
    uint64_t cursor=0;
    for(int frame=0;frame<2000;frame++) {
        for(int j=0;j<repeats[frame%8];j++) {
            const auto slot=cursor%3;
            ring[slot]=++cursor;
            lastRead[frame%3]=cursor;
            for(auto serial:lastRead)if(serial) {
                bool reused=ring[(serial-1)%3]!=serial;
                assert(reused==warp::retired(cursor,serial,3));
            }
        }
    }
}
