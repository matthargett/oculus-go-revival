// SPDX-License-Identifier: GPL-3.0-only
// Exercise conservative volume and surface rejection in single precision.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>

using std::max;
using std::min;
using std::abs;
struct V { float x,y,z; };
V operator-(V a,V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
V operator*(V v,float s) { return {v.x*s,v.y*s,v.z*s}; }
float dot(V a,V b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
V cross(V a,V b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
V normalize(V a) {return a*(1.f/std::sqrt(dot(a,a)));}

struct Samples {int count=0,rejected=0,nonzero=0; float maxError=0;};
void volume(Samples &s,V v,V d,V l,float end,float r) {
    float k=dot(d,l), z=dot(v,l);
    V p=d-l*k, axis=cross(d,l);
    float a=max(.0001f,1.f-k*k), b=k<0?min(-.0001f,k):max(.0001f,k);
    auto clip=[&](bool useReciprocal) {
        float mid=useReciprocal?dot(v,p)*(1.f/a):dot(v,p)/a;
        V closest=v-l*z-p*mid;
        float disc=r*r-dot(closest,closest);
        float half=std::sqrt(max(0.f,useReciprocal?disc*(1.f/a):disc/a));
        float cap=useReciprocal?z*(1.f/b):z/b;
        float lo=max(0.f,mid-half),hi=min(end,mid+half);
        if(k<0) lo=max(lo,cap); else hi=min(hi,cap);
        return max(0.f,hi-lo);
    };
    float exact=clip(false);
    float h=dot(axis,v);
    bool reject=max(min(-.0001f,k)*end-z,h*h-dot(axis,axis)*r*r)>.0001f;
    assert(!reject || exact==0.f);
    float error=abs(exact-(reject?0.f:clip(true)));
    s.maxError=max(error,s.maxError);
    ++s.count; s.rejected+=reject; s.nonzero+=exact>0;
}

void box(Samples &s,V v,V l,float angle,float b) {
    float z=dot(v,l),pen=.012f+.095f*max(0.f,z-b);
    auto spin=[&](V p) {
        float x=std::cos(angle)*p.x-std::sin(angle)*p.z;
        return V{.94f*x-.342f*p.y,.342f*x+.94f*p.y,
                 std::sin(angle)*p.x+std::cos(angle)*p.z};
    };
    V p=spin(v),d=spin(l),dist=cross(p,d);
    auto inside=[&](float value,float x,float y,float zAxis) {
        return abs(value)-b*(abs(x)+abs(y)) < pen*std::sqrt(max(.0001f,1.f-zAxis*zAxis));
    };
    bool covered=z>0 && inside(dist.x,d.y,d.z,d.x) && inside(dist.y,d.x,d.z,d.y)
                     && inside(dist.z,d.x,d.y,d.z);
    // If covered, |p x d| <= 2*b*|d| + pen*sqrt(3-|d|^2+epsilon).
    // spin preserves lengths in xz. The tilt scales xy by 1.000282,
    // so |v x l| <= |p x d|. Both reference lights have length > .999.
    float reach=2.02f*b+1.44f*pen;
    bool reject=max(-z,dot(v,v)-z*z/dot(l,l)-reach*reach)>.0001f;
    assert(!reject || !covered);
    ++s.count; s.rejected+=reject; s.nonzero+=covered;
}

int main() {
    Samples chords,boxes;
    std::mt19937 rng(530);
    std::uniform_real_distribution<float> uniform(-1,1);
    auto draw=[&]() {return uniform(rng);};
    const V lights[]={{-.490f,.837f,.241f},{.6772f,.6791f,-.2831f}};
    const float radii[]={.49f,.43f,.31f,.34f};
    for(int i=0;i<300000;++i) {
        float phase=draw(),phase2=draw();
        V c[]={{-.64f,-.43f+.18f*phase,-2.55f},{.64f,-.64f-.14f*phase,-2.15f},
               {1.79f,-.23f+.25f*phase2,-3.26f},{-1.96f,-.59f-.12f*phase2,-3.42f}};
        V eye={i%2?.03175f:-.03175f,0.f,0.f};
        V surface={5*draw(),i%2?-1.32f:1.8f*draw(),4*draw()-3};
        for(auto l:lights) {
            V ray=normalize({draw(),draw(),i%2?-1.f:draw()});
            if(i%10==0) ray=normalize(l*draw()-ray*.0001f);
            if(i%10==1) ray=normalize(cross(l,ray)-l*.0001f);
            float end=2.75f*(1.f+draw());
            for(int j=0;j<4;++j) volume(chords,c[j]-eye,ray,l,end,radii[j]);
            box(boxes,c[0]-surface,l,draw()*3.15f,.405f);
            box(boxes,c[2]-surface,l,draw()*3.15f,.25f);
        }
    }
    assert(chords.nonzero>1000 && boxes.nonzero>1000);
    printf("volume %d/%d rejected, max chord error %.8g m, boxes %d/%d rejected\n",
           chords.rejected,chords.count,chords.maxError,boxes.rejected,boxes.count);
    assert(chords.maxError<.001f);
}
