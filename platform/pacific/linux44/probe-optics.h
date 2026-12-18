// SPDX-License-Identifier: GPL-2.0-only
// Pacific BOE. Raw row u is horizontal in the headset. The two eyes
// each have a 33x33 vertex lattice over 1280x1440 visible pixels.
#pragma once
#include <stdint.h>
#include <stdlib.h>
static float mesh[33][66][6];
static int have_mesh;

static uint32_t pixel(const struct fb_var_screeninfo *v,int r,int g,int b)
{
    return (v->transp.length==8?255u<<v->transp.offset:0u) |
        ((uint32_t)r<<v->red.offset) | ((uint32_t)g<<v->green.offset) |
        ((uint32_t)b<<v->blue.offset);
}

// 120.96 mm panel width and 63.50 mm lens spacing. The nominal
// infinity markers are at 608.04 and 1951.96, not the half-panel centers.
static int optical_center(int eye) { return eye ? 1952 : 608; }

enum tone { SKY, GRID, REFERENCE, ACCENT, MASK };
static enum tone marker(int eye,int hz,int x,int h)
{
    int d=x*x+h*h, dx=x+(eye?9:-9), near=dx*dx+h*h;
    if ((near>128*128 && near<140*140) || (abs(x)<100 && abs(h+200)<6))
        return ACCENT;
    // Upright L / R above the reticle. One or two bars below.
    int a=x+35,b=h+400;
    if (a>=0 && a<70 && b>=0 && b<90 &&
        (a<12 || (!eye && b>=78) || (eye && (b<11 || (b>=36 && b<47) ||
         (a>=58 && b<=40) || (b>=44 && abs(a-b+23)<8))))) return ACCENT;
    if (abs(x)<70 && (abs(h-338)<10 || (hz==72 && abs(h-380)<10))) return ACCENT;
    if ((d>270*270 && d<275*275) || (d<40*40 && (abs(h)<3||abs(x)<3)))
        return REFERENCE;
    return abs(x)%100<2 || abs(h)%100<2 ? GRID : SKY;
}

// Use the physical link coordinates for the electrical test. A warp at
// the seam must never allow a challenge to change the opposing link.
static void challenge(uint32_t *base,int pitch,const struct fb_var_screeninfo *v,int change)
{
    if (change<1 || change>4) return;
    int center=optical_center((change-1)%2), h=change<=2 ? 220 : -220;
    for (int u=center-45;u<=center+45;u++)
        for (int i=719-h-13;i<=719-h+13;i++)
            base[u*pitch+i]=pixel(v,170,180,190);
}

static inline float interp(float a,float b,float t) { return a+(b-a)*t; }
static inline int tangent_unit(float f) { return (int)(824.f*f+(f<0 ? -.5f : .5f)); }

static void target(uint32_t *base,int pitch,const struct fb_var_screeninfo *v,int hz,int change)
{
    uint32_t palette[]={pixel(v,9,16,30), pixel(v,28,48,62), pixel(v,170,180,190),
                        hz==72?pixel(v,242,153,56):pixel(v,44,192,178), pixel(v,0,0,0)};
    uint32_t mask[]={255u<<v->red.offset,255u<<v->green.offset,255u<<v->blue.offset};
    for (int u=0;u<2560;u++){
        int eye=u/1280;
        uint32_t *row=base+u*pitch;
        if (!have_mesh) {
            int x=u-optical_center(eye);
            for (int i=0;i<1440;i++) row[i]=palette[marker(eye,hz,x,719-i)];
            continue;
        }
        int col=eye*33+(u%1280)/40;
        float s=(u%40+.5f)/40.f;
        for (int j=0;j<32;j++){
            float a[6],b[6];
            for (int k=0;k<6;k++){
                a[k]=interp(mesh[j][col][k],mesh[j][col+1][k],s);
                b[k]=interp(mesh[j+1][col][k],mesh[j+1][col+1][k],s);
            }
            for (int i=0;i<45;i++){
                float t=(i+.5f)/45.f;
                uint32_t rgb=palette[MASK];
                for (int c=0;c<3;c++){
                    int k=2*c;
                    float tx=interp(a[k],b[k],t), ty=interp(a[k+1],b[k+1],t);
                    if (tx<=-1 || tx>=1 || ty<=-1 || ty>=1) continue;
                    int x=tangent_unit(tx),h=tangent_unit(ty);
                    rgb |= palette[marker(eye,hz,x,h)] & mask[c];
                }
                row[1439-(j*45+i)]=rgb;
            }
        }
    }
    challenge(base,pitch,v,change);
}
