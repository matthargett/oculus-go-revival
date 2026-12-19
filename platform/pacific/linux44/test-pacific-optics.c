// SPDX-License-Identifier: GPL-2.0-only
// cc -std=c11 -Wall -Wextra -Werror -O2 test-pacific-optics.c -o /tmp/go-optics
// /tmp/go-optics [optional private Pacific BOE v6 mesh]
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct fb_bitfield { unsigned offset, length; };
struct fb_var_screeninfo { struct fb_bitfield red, green, blue, transp; };
#include "probe-optics.h"

enum { PITCH = 1472, N = 2560 * PITCH };
static uint32_t base[N], scratch[N];
static const struct fb_var_screeninfo rgba = {{0,8},{8,8},{16,8},{24,8}};
static const struct fb_var_screeninfo bgra = {{16,8},{8,8},{0,8},{24,8}};

// Invert the primary display's 90 degree transform. All assertions use
// logical top-left coordinates. Each eye spans both serial links.
static uint32_t at(int u, int v) { return base[PITCH*u + 1439-v]; }

static uint32_t green_at(int u, int v) { return at(u,v)&0xff00u; }

static void check_rectangles(int hz)
{
    for (int k=1; k<=4; ++k) {
        memset(scratch, 0xa5, sizeof(scratch));
        target(scratch, PITCH, &rgba, hz, k);
        int cx = k%2 ? 608 : 1952, cy = k<=2 ? 940 : 500;
        unsigned count = 0;
        for (int u=0; u<2560; ++u) for (int i=0; i<PITCH; ++i) {
            int off = u*PITCH+i;
            if (scratch[off] == base[off]) continue;
            assert(u/1280 == (k-1)%2 && i/720 == (k-1)/2);
            assert(abs(u-cx)<=45 && abs(1439-i-cy)<=13);
            assert(scratch[off] == 0xffbeb4aa);
            count++;
        }
        assert(count == 91*27);
    }
}

static void chart(int hz, int calibrated)
{
    have_mesh = calibrated;
    memset(base, 0xa5, sizeof(base));
    target(base, PITCH, &rgba, hz, 0);
    for (int u=0; u<2560; ++u) {
        for (int i=0; i<1440; ++i) assert((base[u*PITCH+i] >> 24) == 255);
        for (int i=1440; i<PITCH; ++i) assert(base[u*PITCH+i] == 0xa5a5a5a5);
    }
    uint32_t ink = hz==72 ? 0xff3899f2 : 0xffb2c02c;
    for (int e=0; e<2; ++e) {
        int x = e ? 1952 : 608;
        assert(at(x,720) == 0xffbeb4aa);
        assert(at(x+10,730) == 0xff1e1009);
        assert(green_at(x,720-(calibrated?196:200)) == (ink&0xff00u));
        // The left glyph has a foot and no upper bowl, the right a bowl
        // and a diagonal. Neither label belongs beneath the reticle.
        // Glyph edges can separate by several pixels under chromatic
        // correction. Use the central green ray for glyph and bar probes.
        int top=720-(calibrated?366:395), bottom=720-(calibrated?301:316);
        assert(green_at(x-29,top) == (ink&0xff00u));
        assert((green_at(x+18,top) == (ink&0xff00u)) == (e==1));
        assert((green_at(x+4,bottom) == (ink&0xff00u)) == (e==0));
        assert((green_at(x-5,720-(calibrated?327:347)) == (ink&0xff00u)) == (e==1));
        assert(green_at(x,720+(calibrated?318:338)) == (ink&0xff00u));
        assert((green_at(x,720+(calibrated?353:380)) == (ink&0xff00u)) == (hz==72));
        // Independently measure ring diameters and signed parallax from
        // the extrema of the horizontal scan, separately for R, G and B.
        for (int c=0; c<3; ++c) for (int near=0; near<2; ++near) {
            int lo=400, hi=-400;
            uint32_t m=255u<<(8*c), expected=near?ink:0xffbeb4aa;
            for (int d=-300; d<=300; ++d) {
                if (abs(d)<80 || (at(x+d,720)&m)!=(expected&m)) continue;
                if (d<lo) lo=d;
                if (d>hi) hi=d;
            }
            int offset = near ? (e?-9:9) : 0;
            assert(abs(lo+hi-2*offset)<=2);
            // Both measured BOE v6 profiles share the green rays. The
            // red and blue profiles vary by up to two diameter pixels.
            static const int diam[2][3]={{530,527,521},{277,275,272}};
            if (calibrated) assert(abs(hi-lo-diam[near][c])<=2);
            else assert(hi-lo==(near?278:548));
        }
    }
    if (calibrated) assert(at(0,0)==0xff000000 && at(2559,1439)==0xff000000);
    if (hz==72) check_rectangles(hz);
}

static void artificial(void)
{
    have_mesh=1;
    for (int y=0; y<33; ++y) for (int x=0; x<66; ++x) {
        // Clipping at both exact tangent limits. The duplicated middle
        // column belongs to two independent eyes with different samples.
        for (int c=0; c<6; c+=2) {
            mesh[y][x][c] = x<31 ? -1.f : x>34 ? 1.f : 0.f;
            mesh[y][x][c+1] = (x==33 || x==34) ? 134.f/824 : 0.f;
        }
    }
    // One 40x45 cell. At its (10.5,22.5) sample R sees the center
    // reticle, G the sky and B a stripe. The mixed term distinguishes
    // bilinear filtering from nearest-neighbor and triangle interpolation.
    for (int j=0; j<2; ++j) for (int i=0; i<2; ++i) {
        float *m=mesh[16+j][15+i];
        m[0]=(40*i-10.5f)*2/824; m[1]=(45*j-22.5f)*2/824;
        m[2]=43.f/824; m[3]=42.f/824;
        m[4]=0; m[5]=(-200.f+(1800*i*j-236.25f)*.1f)/824;
    }
    target(base, PITCH, &bgra, 60, 0);
    assert(at(610,742) == 0xffaa10b2);
    assert(at(1279,720) == 0xffaab4be && at(1280,720) == 0xff2cc0b2);
    assert(at(0,720) == 0xff000000 && at(2559,720) == 0xff000000);
}

int main(int argc, char **argv)
{
    assert(argc==1 || argc==2);
    chart(60,0);
    chart(72,0);
    artificial();
    puts("Pacific fallback, link challenges and synthetic RGB mesh passed.");
    if (argc==2) {
        FILE *f=fopen(argv[1],"rb");
        uint32_t h[18];
        assert(f && fread(h,sizeof(h),1,f)==1 && h[0]==0x56347806);
        assert(h[6]==32 && h[7]==32 && h[12]==2560 && h[13]==1440);
        assert(fread(mesh,sizeof(mesh),1,f)==1 && fgetc(f)==EOF && !ferror(f));
        fclose(f);
        chart(60,1);
        chart(72,1);
        puts("Private BOE v6 mesh passed at both rates.");
    }
    return 0;
}
