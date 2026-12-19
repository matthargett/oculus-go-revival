// SPDX-License-Identifier: GPL-3.0-only
#include <cassert>
#include <cstdio>
#include <cstring>

static char line[512];
#define LOG(...) std::snprintf(line,sizeof(line),__VA_ARGS__)
#include "rate.h"
#include "quality.h"

int main() {
    using namespace prism;
    for(int eye=384;eye<=1280;eye+=128) {
        for(int source=320;source<=eye;source+=16) {
            char w[8],h[8],s[8];
            std::snprintf(w,sizeof w,"%d",eye);
            std::snprintf(h,sizeof h,"%d",eye*9/8);
            std::snprintf(s,sizeof s,"%d",source);
            Quality q{};
            assert(quality(q,w,h,s,"0"));
            assert(q.width==eye && q.height==eye*9/8);
            assert(q.inner==source && q.innerHeight==source*9/8);
            assert(q.center==(eye==source ? 1.f : 0.f));
        }
    }
    Rate r{};
    int64_t t=0;
    for(int i=0;i<36;++i) {
        assert(!*line);
        r.record(t+=20000000);
    }
    assert(strstr(line,"n=24 frame=36 ns=720000000 elapsed_ns=480000000 fps=50.000 "));
    for(int i=24;i;--i) r.record(t+=i*1000000);
    assert(strstr(line,"frame=60 "));
    assert(strstr(line,"median_us=12500 p95_us=23000 max_us=24000"));
    r.end(false);
    assert(!r.prev && !r.n && !r.frame && !r.elapsed);
}
