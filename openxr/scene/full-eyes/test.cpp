// SPDX-License-Identifier: GPL-2.0-only
// c++ -std=c++17 -O2 -I.. test.cpp -o /tmp/test-eyes && /tmp/test-eyes
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
#include "quality.h"

namespace prism {
struct Frame { float eye[2][4],rot[2][4]; };
}
#define LOG(...) ((void)std::printf(__VA_ARGS__), (void)std::putchar('\n'))
#include "verify.h"

int main() {
    using namespace prism;
    using namespace prism::full;
    Quality q{};
    assert(quality(q,"","","","") && q.width==1024 && q.inner==384);
    assert(quality(q,"1280","1440","","") && q.inner==384 && q.innerHeight==432);
    assert(!dimensions(q.inner,q.innerHeight,2,2));
    assert(quality(q,"1280","1440","0",""));
    assert(dimensions(q.inner,q.innerHeight,2,2) && q.center==1.f);
    assert(!dimensions(1440,1280,2,2) && !dimensions(W,H,1,2));
    Frame f{};
    f.eye[0][0]=-.03175f;
    f.eye[1][0]=.03175f;
    f.rot[0][3]=1.f;
    assert(std::abs(separation(f)-.0635f)<1.e-6f);
    f.rot[0][3]=0.f;
    f.rot[0][1]=1.f;
    assert(std::abs(separation(f)+.0635f)<1.e-6f);
    f.eye[1][0]=f.eye[0][0];
    assert(separation(f)==0.f);

    constexpr uint32_t l=0xffabcdefu, r=0xff646453u;
    std::vector<uint32_t> data(4*N);
    auto check=[&](uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
        for(int i=0;i<N;++i) {
            data[i]=a; data[N+i]=b;
            data[2*N+i]=c; data[3*N+i]=d;
        }
        return compare("host",data.data());
    };
    assert(check(l,r,l,r));
    assert(check(l,r,l+1,r-1));
    assert(!check(l,r,r,l));
    assert(!check(l,l,l,l));
    assert(!check(l,r,l,l));
    assert(!check(l,r,l-10,r));
    assert(!check(l,r,l,r&0xffffff));
    assert(!check(l,0xff000000u,l,0xff000000u));
    puts("Full-eye checks passed");
}
