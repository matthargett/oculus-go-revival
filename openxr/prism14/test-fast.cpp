// SPDX-License-Identifier: GPL-3.0-only
// Compare perspective interpolation on the CPU with exact ray interpolation.
#include "lens.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cassert>
using namespace optics;
struct Ray {float x,y,z;};
static Ray turn(float x,float y,float z,float w,const float *t){
    float a=t[0],b=-t[1],c=-1;
    float d=2*(y*c-z*b),e=2*(z*a-x*c),f=2*(x*b-y*a);
    return {a+w*d+y*f-z*e,b+w*e+z*d-x*f,-(c+w*f+x*e-y*d)};
}
static float compare(const Ray &a,const Ray &b,const Ray &c,
                     float ga,float gb,float gc,float u,float v,float w,int &clip){
    float px=u*a.x+v*b.x+w*c.x,py=u*a.y+v*b.y+w*c.y,pz=u*a.z+v*b.z+w*c.z;
    float x=px/pz, y=py/pz;
    float g=u*ga+v*gb+w*gc;
    float tx=(u*ga*(a.x/a.z)+v*gb*(b.x/b.z)+w*gc*(c.x/c.z))/g;
    float ty=(u*ga*(a.y/a.z)+v*gb*(b.y/b.z)+w*gc*(c.y/c.z))/g;
    float tj=std::max(fabsf(tx),fabsf(ty));
    if((std::max(fabsf(px),fabsf(py))<=pz)!=(tj<=1)){
        ++clip;
        assert(fabsf(tj-1)*1280 < .15f);
    }
    return hypotf((x-tx)*640.f,(y-ty)*720.f);
}
int main(){
    constexpr float weights[][3]={{.5f,.5f,0},{.5f,0,.5f},{0,.5f,.5f},{.33f,.34f,.33f},
                                  {.25f,.25f,.5f},{.25f,.5f,.25f},{.5f,.25f,.25f}};
    unsigned n=0;
    int clip=0;
    float peak[3]{};
    for(int k=0;k<90;k++){
        double theta=k*2.399963229728653;
        double dz=2*(k+.5)/90.-1;
        double l=sqrt(1-dz*dz);
        float s=k==0?0:(k<20?.0001f*k:.006f),w=sqrtf(1-s*s);
        for(auto &eye:mesh){
            Ray rays[1089][3];
            for(int i=0;i<1089;i++){
                const auto &t=eye[i];
                const float *rgb[]={t.red,t.green,t.blue};
                for(int j=0;j<3;j++){
                    rays[i][j]=turn(s*l*cos(theta),s*l*sin(theta),s*dz,w,rgb[j]);
                    assert(rays[i][j].z>.944f);
                }
            }
            for(int j=0;j<6144;j+=3){
                auto *a=rays[indices[j]],*b=rays[indices[j+1]],*c=rays[indices[j+2]];
                for(auto &p:weights)for(int channel=0;channel<3;channel++){
                    float err=compare(a[channel],b[channel],c[channel],a[1].z,b[1].z,c[1].z,
                                      p[0],p[1],p[2],clip);
                    peak[channel]=std::max(peak[channel],err);++n;
                }
            }
        }
    }
    printf("%u projected rays. Peak R/G/B error at 1280x1440 = %.6f, %.6f, %.6f px. Mask flips at edge = %d\n",
           n,peak[0],peak[1],peak[2],clip);
    assert(peak[0] < .1f && peak[1] < .003f && peak[2] < .1f);
}
