// SPDX-License-Identifier: GPL-2.0-only
// Offline, for a resting Pacific running the illuminated Prism scene.
// Compare three independent Android 7.1 and 14 captures. The scene clocks
// need not coincide. This tests coverage, parallax and change, not latency.
#include "lens.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <zlib.h>

namespace {
constexpr int W = 1280, H = 1440, N = W*H;
using Byte = unsigned char;
using Bytes = std::vector<Byte>;

void check(bool good, const char *reason) {
    if (!good) throw std::runtime_error(reason);
}

uint32_t be(const Byte *p) {
    return (uint32_t(p[0])<<24) | (p[1]<<16) | (p[2]<<8) | p[3];
}

// Restricted to trusted stock screencap PNGs, 2560x1440 RGBA8, no interlace.
// Preserve exact 8-bit codes, ignoring alpha, ICC and transfer functions.
Bytes stock(const Bytes &file) {
    check(file.size() >= 45 && !std::memcmp(file.data(), "\211PNG\r\n\032\n", 8)
          && be(&file[8]) == 13 && !std::memcmp(&file[12], "IHDR", 4)
          && be(&file[16]) == W*2 && be(&file[20]) == H
          && !std::memcmp(&file[24], "\010\006\000\000\000", 5), "expected Go screencap PNG");
    Bytes data;
    size_t pos = 8;
    while (pos + 12 <= file.size()) {
        size_t n = be(&file[pos]);
        check(n <= file.size()-pos-12, "truncated PNG");
        const Byte *tag = &file[pos+4];
        check(crc32(0, tag, n+4) == be(tag+4+n), "bad PNG CRC");
        if (!std::memcmp(tag, "IDAT", 4)) data.insert(data.end(), tag+4, tag+4+n);
        pos += 12+n;
        if (!std::memcmp(tag, "IEND", 4)) break;
    }
    check(pos == file.size() && !std::memcmp(&file[pos-8], "IEND", 4), "bad PNG end");
    constexpr int stride = W*2*4;
    Bytes buf((stride+1)*H), pixels(stride*H);
    uLongf len = buf.size();
    check(uncompress(buf.data(), &len, data.data(), data.size()) == Z_OK
          && len == buf.size(), "bad PNG data");
    for (int y=0; y<H; ++y) {
        auto row = &buf[(stride+1)*y];
        check(row[0] <= 4, "bad PNG filter");
        auto out = &pixels[stride*y];
        for (int x=0; x<stride; ++x) {
            int a = x>=4 ? out[x-4] : 0, b = y ? out[x-stride] : 0;
            int c = y && x>=4 ? out[x-stride-4] : 0, p = a+b-c;
            int da = std::abs(p-a), db = std::abs(p-b), dc = std::abs(p-c);
            int paeth = da<=db && da<=dc ? a : db<=dc ? b : c;
            int prediction[] = {0, a, b, (a+b)/2, paeth};
            out[x] = Byte(row[x+1]+prediction[row[0]]);
        }
    }
    return pixels;
}

Bytes read(const char *path, bool png) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto size = f.tellg();
    check(f && size>0 && size<32*1024*1024, "missing, empty or oversized capture");
    Bytes file(static_cast<size_t>(size));
    check(bool(f.seekg(0).read(reinterpret_cast<char*>(file.data()), size)), "bad capture read");
    if (png) return stock(file);
    check(file.size() == 16+8*N, "bad Android 14 raw length");
    uint32_t h[4];
    std::memcpy(h, file.data(), 16);
    bool rotated = h[0]==H && h[1]==2*W;
    check((rotated || (h[0]==2*W && h[1]==H)) && (h[2]==1 || h[2]==2),
          "expected Android 14 little-endian RGBA/RGBX raw");
    if (!rotated) return Bytes(file.begin()+16, file.end());
    Bytes rows(8*N);
    for (int y=0; y<H; ++y) for (int x=0; x<2*W; ++x)
        std::memcpy(&rows[4*(2*W*y+x)], &file[16+4*(x*H+H-1-y)], 4);
    return rows;
}

struct Point {
    float x, y;
    Point operator-(Point other) const { return {x-other.x, y-other.y}; }
    float cross(Point p) const { return x*p.y-y*p.x; }
};

using Maps = std::array<std::vector<Point>, 2>;

// Rasterize the mesh in tangent space. Recover each display pixel center
// with barycentric interpolation, ignoring rays outside the physical panel.
Maps inverse() {
    Maps maps;
    for (int e=0; e<2; ++e) {
        maps[e].resize(N, {-1,-1});
        auto vs = optics::mesh[e];
        auto tangent = [](const optics::Vertex &p) {
            return Point{(1+p.green[0])*W*.5f-.5f, (1+p.green[1])*H*.5f-.5f};
        };
        for (int t=0; t<6144; t+=3) {
            auto index = optics::indices+t;
            auto &i = vs[index[0]], &j = vs[index[1]], &k = vs[index[2]];
            Point a = tangent(i), b = tangent(j), c = tangent(k);
            Point u = b-a, v = c-a;
            float det = u.cross(v);
            check(det>0, "folded mesh");
            int x0 = std::max(0, int(std::ceil(std::min({a.x,b.x,c.x}))));
            int y0 = std::max(0, int(std::ceil(std::min({a.y,b.y,c.y}))));
            int x1 = std::min(W-1, int(std::floor(std::max({a.x,b.x,c.x}))));
            int y1 = std::min(H-1, int(std::floor(std::max({a.y,b.y,c.y}))));
            for (int y=y0; y<=y1; ++y) for (int x=x0; x<=x1; ++x) {
                Point d = Point{float(x),float(y)}-a;
                float r = d.cross(v)/det, s = u.cross(d)/det, q = 1-r-s;
                if (std::min({q,r,s}) < -1.e-5f) continue;
                auto project = [&](int axis, int size) {
                    return (q*i.pos[axis]+r*j.pos[axis]+s*k.pos[axis])*size-.5f;
                };
                maps[e][y*W+x] = {project(0,W), project(1,H)};
            }
        }
    }
    return maps;
}

Bytes green(const Maps &maps, const Bytes &f, int e) {
    Bytes result(N);
    for (int i=0; i<N; ++i) {
        auto p = maps[e][i];
        if (p.x<0 || p.x>=W-1 || p.y<0 || p.y>=H-1) continue;
        int x = int(p.x), y = int(p.y);
        float u = p.x-x, v = p.y-y;
        auto row = [&](int dy) {
            int j = ((y+dy)*W*2+x+e*W)*4+1;
            return (1-u)*f[j]+u*f[j+4];
        };
        result[i] = Byte((1-v)*row(0)+v*row(1)+.5f);
    }
    return result;
}

// As in verify_screen.py, but compare only green after inverse mapping.
// The two systems clip the RGB channels differently at the outer edges.
struct Matches {
    int positive, negative, median;
    bool pass() const { return positive>=8 && positive>=3*negative; }
};
Matches disparity(const Bytes &l, const Bytes &r) {
    std::vector<int> pos;
    int neg=0;
    for (int y=384; y<1152; y+=64) for (int x=64; x<W-64; x+=64) {
        int cost[113]{};
        for (int k=0; k<113; ++k) for (int dy=0; dy<64; dy+=7)
            for (int dx=0; dx<64; dx+=7) {
                int i = (y+dy)*W+x+dx;
                cost[k] += std::abs(l[i]-r[i+56-k]);
            }
        int best = int(std::min_element(cost,cost+113)-cost);
        if (cost[56]<400 || std::abs(best-56)<3 || std::abs(best-56)>48) continue;
        int other = best<56 ? *std::min_element(cost+56,cost+113)
                            : *std::min_element(cost,cost+57);
        if (2*cost[best]>=other) continue;
        if (best>56) pos.push_back(best-56);
        else ++neg;
    }
    std::sort(pos.begin(),pos.end());
    return {int(pos.size()), neg, pos.empty()?0:pos[pos.size()/2]};
}

void verify(const Maps &maps, int os, int n, const Bytes &f, const Bytes &prev) {
    bool distinct = false;
    for (int y=0; y<H && !distinct; ++y) {
        auto line = &f[y*2*W*4];
        distinct = std::memcmp(line,line+W*4,W*4)!=0;
    }
    check(distinct, "duplicated eye");
    Bytes l = green(maps,f,0), r = green(maps,f,1);
    auto m = disparity(l,r), swap = disparity(r,l), dup = disparity(l,l);
    std::printf("os=%d sample=%d pos=%d neg=%d median_px=%d swapped=%d/%d duplicated=%d/%d\n",
        os,n,m.positive,m.negative,m.median,swap.positive,swap.negative,dup.positive,dup.negative);
    check(m.pass() && !swap.pass() && !dup.pass(), "ambiguous or reversed stereo");
    for (int e=0; e<2; ++e) {
        int lit=0, offset=0, mismatch=0, changed=0;
        for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
            int i = (y*W*2+x+e*W)*4;
            if (f[i+1]>3) { ++lit; offset+=x-W/2; }
            mismatch += (f[i]>3)!=(f[i+2]>3);
            if (!prev.empty()) changed += std::abs(f[i+1]-prev[i+1])>8;
        }
        check(lit>N/2, "missing eye");
        std::printf("eye=%d green=%d center_x=%.3f rb_mask_diff=%d change_gt8=%d\n",
            e,lit,W*.5+offset/double(lit)+.5,mismatch,changed);
        check(prev.empty() || changed>N/200, "stale eye");
    }
}

void coverage(const Bytes &a, const Bytes &b) {
    for (int e=0; e<2; ++e) {
        int either[3]{}, both[3]{};
        for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
            int i = (y*W*2+x+e*W)*4;
            for (int c=0; c<3; ++c) {
                either[c] += a[i+c]>3 || b[i+c]>3;
                both[c] += a[i+c]>3 && b[i+c]>3;
            }
        }
        auto iou = [&](int c) { return both[c]/double(std::max(1,either[c])); };
        std::printf("eye=%d mask_iou_rgb=%.6f,%.6f,%.6f\n", e,iou(0),iou(1),iou(2));
        check(iou(1)>.99, "green coverage mismatch");
    }
}
}

int main(int argc, char **argv) {
    if (argc!=7) {
        std::fprintf(stderr, "usage: verify_series stock{1,2,3}.png trial{1,2,3}.raw\n");
        return 2;
    }
    try {
        Maps maps = inverse();
        Bytes a, b;
        for (int n=1; n<=3; ++n) {
            Bytes stockFrame = read(argv[n],true), trialFrame = read(argv[n+3],false);
            verify(maps,7,n,stockFrame,a);
            verify(maps,14,n,trialFrame,b);
            coverage(stockFrame,trialFrame);
            a.swap(stockFrame);
            b.swap(trialFrame);
        }
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    std::puts("PASS");
}
