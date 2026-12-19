// SPDX-License-Identifier: GPL-3.0-only
// Host-only positive and negative controls for audit-warp.h. No graphics APIs.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdarg>

bool pass;
static void logLine(const char*fmt,...) {
    char line[512]{};
    va_list ap;
    va_start(ap,fmt); std::vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    if(std::strstr(line," PASS ")) pass=true;
    puts(line);
}
#define LOG(...) logLine(__VA_ARGS__)
#include "audit.h"
#include "audit-warp.h"

namespace {
using namespace audit;
uint32_t input[4*N];

uint32_t source(int e,int x,int y) {
    int dx=x+(e?38:0);
    int r=30+(dx/11+y/17)*5%208, g=10+(dx/8%2)*75+y%105, b=25+dx%184;
    return r | g<<8 | b<<16;
}

// Independent bilinear reference in top-down screen space.
int texel(int e,int k,double u,double v) {
    if(u<0||u>1||v<0||v>1) return 0;
    u=fmin(W-1.,fmax(0.,W*u-.5));
    v=fmin(H-1.,fmax(0.,H*v-.5));
    double value=0;
    for(int j=int(v);j<=std::ceil(v);j++) for(int i=int(u);i<=std::ceil(u);i++)
        value+=(1-std::abs(u-i))*(1-std::abs(v-j))*((source(e,i,j)>>(k*8))&255);
    return int(value+.5);
}

void test(bool gl,bool portrait,bool bgra,bool swap,bool badPose) {
    int width=portrait?H:2*W, height=portrait?2*W:H;
    float q[8]{};
    for(int e=0;e<2;e++) {
        double angle=e==0?.010:-.008;
        q[4*e+(e==0?1:0)]=std::sin(.5*angle);
        q[4*e+3]=std::cos(.5*angle);
        double ca=std::cos(angle), sa=std::sin(angle);
        auto mesh=optics::mesh[e];
        for(int y=0;y<H;y++) for(int x=0;x<W;x++) {
            input[e*N+(gl?H-1-y:y)*W+x]=source(e,x,y);
            int tx=x/40, ty=y/45;
            double fx=(x+.5)/40-tx, fy=(y+.5)/45-ty;
            // Use stored index order, independent of the audit's mesh traversal.
            auto tri=&optics::indices[6*(32*ty+tx)+(fx+fy>1?3:0)];
            double weights[3]{1-fx-fy,fx,fy};
            if(fx+fy>1) {
                weights[0]=1-fx;weights[1]=1-fy;weights[2]=fx+fy-1;
            }
            unsigned rgb=0;
            for(int k=0;k<3;k++) {
                double rx=0,ry=0,rz=0;
                for(int j=0;j<3;j++) {
                    auto &p=mesh[tri[j]];
                    auto t=k==0?p.red:k==1?p.green:p.blue;
                    double a=t[0],b=-t[1];
                    // GL +Y up, forward -Z. Yaw for left, pitch for right.
                    rx+=weights[j]*(e?a:ca*a-sa);
                    ry+=weights[j]*(e?ca*b+sa:b);
                    rz+=weights[j]*(e?sa*b-ca:-sa*a-ca);
                }
                int code=texel(e^int(swap),k,.5-.5*rx/rz,.5+.5*ry/rz);
                rgb|=code<<(8*(bgra?2-k:k));
            }
            int sx=portrait?H-1-y:x+W*e,sy=portrait?x+W*e:y;
            input[2*N+width*(gl?height-1-sy:sy)+sx]=rgb;
        }
    }
    if(badPose) { q[1]*=-1;q[4]*=-1; }
    pass=false;
    checkWarp(input,width,height,gl,bgra,q);
    if(pass!=( !badPose && !swap)) std::abort();
}
}

int main() {
    test(false,false,false,false,false);
    test(false,true,true,false,false);
    test(true,false,false,false,false);
    test(true,true,false,false,false);
    test(true,false,false,true,false);
    test(false,true,true,false,true);
}
