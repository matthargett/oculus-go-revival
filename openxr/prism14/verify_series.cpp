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

Bytes read(const char *path, bool png, uint32_t *metadata=nullptr) {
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
    if (metadata) std::memcpy(metadata,h,sizeof(h));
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

// An upside-down image with the eyes exchanged can still have positive
// horizontal disparity. Check a separate landmark in both corrected eyes.
// The illuminated pavilion has two bright, closely spaced ceiling rings.
int ringColumns(const Bytes &g, bool invert) {
    int result=0;
    for (int x=128; x<W-128; x+=8) {
        int start=0, last=0;
        for (int y=80; y<500; ++y) {
            if (g[(invert?H-1-y:y)*W+x]>=158) {
                if (!start) start=y;
            } else if (start) {
                if (y-start>=2 && y-start<=20) {
                    if (last && start-last>=32 && start-last<=80) {
                        ++result;
                        break;
                    }
                    last=start;
                }
                start=0;
            }
        }
    }
    return result;
}

// Measure isolated high-contrast near-axis transitions in the lower
// checker region. Average the adjacent plateaus and interpolate the
// 20% and 80% crossing positions. Report in corrected green pixels.
void detail(const Maps &maps, const Bytes &f) {
    for (int e=0; e<2; ++e) {
        auto g=green(maps,f,e);
        int top=ringColumns(g,false), bottom=ringColumns(g,true);
        std::printf("eye=%d ring_columns=%d inverted=%d\n",e,top,bottom);
        check(top>=64 && top>bottom*2, "expected upright pavilion");
        for (int step : {1,W}) {
            std::vector<float> widths, contrasts;
            int orthogonal=step==1?W:1;
            for (int y=1176; y<1384; y+=(step==1?4:1))
                for (int x=160; x<1120; x+=(step==1?1:4)) {
                    int i=y*W+x;
                    auto p=[&](int n) { return float(g[i+n*step]); };
                    float a=0, b=0;
                    for(int n=6;n<=9;++n) {a+=p(-n);b+=p(n+1);}
                    a*=.25f;
                    b*=.25f;
                    if (std::abs(a-b)<32 || std::min(a,b)<10) continue;
                    float variation=0;
                    for(int n=6;n<=9;++n)
                        variation=std::max({variation,std::abs(p(-n)-a),std::abs(p(n+1)-b)});
                    if (variation>5) continue;
                    auto normalized=[&](int n) {return (p(n)-a)/(b-a);};
                    if (normalized(0)>.5f || normalized(1)<=.5f) continue;
                    int across=std::abs(g[i+2*orthogonal]-g[i-2*orthogonal]);
                    if (across>.35f*std::abs(p(2)-p(-2))) continue;
                    auto crossing=[&](float t) {
                        for (int n=-6;n<=6;++n) {
                            float left=normalized(n), right=normalized(n+1);
                            if (left<=t && right>t) return n+(t-left)/(right-left);
                        }
                        return -100.f;
                    };
                    float w=crossing(.8f)-crossing(.2f);
                    if (!(w>0 && w<12)) continue;
                    widths.push_back(w);
                    contrasts.push_back(std::abs(a-b));
                }
            check(widths.size()>=24, "too few floor transitions");
            std::sort(widths.begin(),widths.end());
            std::sort(contrasts.begin(),contrasts.end());
            size_t n=widths.size();
            std::printf("eye=%d axis=%c count=%zu width20_80_px=%.3f,%.3f,%.3f contrast=%.1f\n",
                e,step==1?'x':'y',n,widths[n/4],widths[n/2],widths[3*n/4],contrasts[n/2]);
        }
    }
}

void single(const char *stockPath,const char *priorPath,const char *trialPath) {
    auto maps=inverse();
    auto a=read(stockPath,true), b=read(priorPath,false), c=read(trialPath,false);
    for (auto f:{&a,&b,&c}) {
        std::printf("frame=%s\n",f==&a?"stock":f==&b?"baseline":"trial");
        verify(maps,f==&a?7:14,1,*f,{});
        detail(maps,*f);
    }
    std::puts("coverage=stock_vs_trial");
    coverage(a,c);
    std::puts("coverage=baseline_vs_trial");
    coverage(b,c);
}

void landscape(const char *path,const char *output) {
    uint32_t header[4];
    auto frame=read(path,false,header);
    header[0]=W*2;
    header[1]=H;
    auto *file=std::fopen(output,"wbx");
    check(file, "cannot create new output");
    bool ok=std::fwrite(header,sizeof(header),1,file)==1 &&
            std::fwrite(frame.data(),1,frame.size(),file)==frame.size();
    if (std::fclose(file) || !ok) {
        std::remove(output);
        throw std::runtime_error("failed writing landscape output");
    }
}
}

int main(int argc, char **argv) {
    try {
        if (argc==5 && !std::strcmp(argv[1],"--single")) {
            single(argv[2],argv[3],argv[4]);
            std::puts("PASS");
            return 0;
        }
        if (argc==4 && !std::strcmp(argv[1],"--landscape")) {
            landscape(argv[2],argv[3]);
            return 0;
        }
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    if (argc!=7) {
        std::fprintf(stderr, "usage: verify_series stock{1,2,3}.png trial{1,2,3}.raw\n"
                             "       verify_series --single stock.png baseline.raw trial.raw\n"
                             "       verify_series --landscape input.raw new.raw\n");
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
