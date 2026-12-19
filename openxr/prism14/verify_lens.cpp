// SPDX-License-Identifier: GPL-2.0-only
// Host check of a static-head Pacific Prism screencap against the actual mesh.
// This checks coverage and channel order. It cannot verify physical optics,
// pose timing or inner-image geometry. Use through-lens tests separately.
#include "lens.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <vector>

namespace {
constexpr int W = 1280, H = 1440;
using optics::Vertex;
struct Counts {
    unsigned inside{}, outside{}, litIn{}, litOut{}, fringe{}, litFringe{};
    double litFraction() const {return double(litIn)/std::max(1u,inside);}
    double leakage() const {return double(litOut)/std::max(1u,outside);}
    double edgeCoverage() const {return double(litFringe)/std::max(1u,fringe);}
};
struct Point {
    int a,b,c;
    double u,v;
    Point(int x,int y) {
        // Centers of output pixels, with a TL-TR-BL / BL-TR-BR split.
        int tl = y/45*33 + x/40;
        u = (x%40+.5)/40;
        v = (y%45+.5)/45;
        if (u+v <= 1) {a=tl; b=tl+1; c=tl+33;}
        else {a=tl+34; b=tl+33; c=tl+1; u=1-u; v=1-v;}
    }
    double radius(const Vertex *vs, float (Vertex::*field)[2]) const {
        auto interpolate = [&](int k) {
            return (1-u-v)*(vs[a].*field)[k] +
                         u*(vs[b].*field)[k] + v*(vs[c].*field)[k];
        };
        return std::max(std::abs(interpolate(0)),std::abs(interpolate(1)));
    }
};
}

int main(int argc,char **argv) {
    if (argc!=2) {std::fprintf(stderr,"Usage: verify_lens screencap.raw\n");return 2;}
    std::FILE *f = std::fopen(argv[1],"rb");
    if (!f) {std::perror("screencap");return 2;}
    uint32_t header[4]{};
    std::vector<unsigned char> pixels(2*W*H*4);
    const bool valid = std::fread(header,sizeof header,1,f)==1 &&
                       std::fread(pixels.data(),pixels.size(),1,f)==1 &&
                       std::fgetc(f)==EOF && !std::ferror(f);
    std::fclose(f);
    bool portrait = header[0]==H && header[1]==2*W;
    if (!valid || (!portrait && !(header[0]==2*W && header[1]==H)) ||
        !(header[2]==1 || header[2]==2)) {
        std::fprintf(stderr,"Expected a little-endian 2560x1440 or 1440x2560 Android 14 RGBA/RGBX raw screencap\n");
        return 2;
    }
    auto pixel = [&](int x,int y) {
        return &pixels[4*(portrait ? x*H + H-1-y : y*(2*W) + x)];
    };
    unsigned different=0, redOnly[2]{}, blueOnly[2]{};
    Counts stats[2][3]{};
    for (int y=0;y<H;++y) for (int x=0;x<W;++x) {
        different += std::memcmp(pixel(x,y),pixel(x+W,y),3)!=0;
        Point p(x,y);
        for (int e=0;e<2;++e) {
            auto *eye = optics::mesh[e];
            double radius[3]{p.radius(eye,&Vertex::red),
                             p.radius(eye,&Vertex::green),
                             p.radius(eye,&Vertex::blue)};
            auto *rgba = pixel(e*W+x,y);
            if (radius[0]<.999 && radius[2]>1.001) {
                redOnly[e] += rgba[0]>3 && rgba[2]<=3;
                blueOnly[e] += rgba[2]>3 && rgba[0]<=3;
            }
            for (int k=0;k<3;k++) {
                Counts &s=stats[e][k];
                bool lit=rgba[k]>3;
                // Ignore a narrow band for late rotation and rounding.
                if (radius[k]<.975) {s.inside++;s.litIn+=lit;}
                if (radius[k]>1.025) {s.outside++;s.litOut+=lit;}
                if (radius[k]>.96 && radius[k]<.975) {s.fringe++;s.litFringe+=lit;}
            }
        }
    }
    // Thresholds assume the illuminated Prism room with a resting headset.
    bool ok = different > W*H/1000;
    for (int e=0;e<2;e++) for(int k=0;k<3;k++) {
        const auto &s=stats[e][k];
        std::printf("eye=%d channel=%c interior=%u lit=%.3f%% edge=%.3f%% outside=%u leak=%.4f%%\n",
                    e,"RGB"[k],s.inside,100*s.litFraction(),100*s.edgeCoverage(),s.outside,100*s.leakage());
        ok = ok && s.inside>W*H/2 && s.outside>W*H/6 &&
             s.litFraction()>.55 && s.edgeCoverage()>.25 && s.leakage()<.005;
    }
    for (int e=0;e<2;++e) {
        std::printf("eye=%d expected_red_fringe red_only=%u blue_only=%u\n",e,redOnly[e],blueOnly[e]);
        ok = ok && redOnly[e] > blueOnly[e] + 100;
    }
    std::printf("different_eye_pixels=%u static_mask=%s\n",different,ok?"PASS":"FAIL");
    return ok ? 0 : 1;
}
