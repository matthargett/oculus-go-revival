// SPDX-License-Identifier: GPL-3.0-only
// Check projected chord geometry and the coverage of the Prism shortcuts.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>
using std::max;
using std::min;
using std::abs;
struct V {double x,y,z;};
V operator-(V a,V b) {return {a.x-b.x,a.y-b.y,a.z-b.z};}
V operator*(V a,double s) {return {a.x*s,a.y*s,a.z*s};}
double dot(V a,V b) {return a.x*b.x+a.y*b.y+a.z*b.z;}
V cross(V a,V b) {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
V unit(V a) {return a*(1./sqrt(dot(a,a)));}
const V lights[]={{-.490,.837,.241},{.6772,.6791,-.2831}};
const double radii[]={.49,.43,.31,.34};
struct Totals {
    int n=0, chords=0,sky=0, pyramid=0, removed=0;
    double original=0.,normalized=0.,peak=0.,mean=0.;
} tally;

double chord(V v,V d,V l,double radius,double end,bool compact) {
    double k=dot(d,l),z=dot(v,l);
    V axis=cross(d,l),p=d-l*k;
    double a=compact?max(.000001,dot(axis,axis)):max(.0001,1.-k*k);
    if (compact && a<.0001) return 0.;
    double mid=dot(v,p)/a;
    V closest=v-l*z-p*mid;
    double h=dot(axis,v);
    double distance2=compact?h*h/a:dot(closest,closest);
    double half=std::sqrt(max(0.,(radius*radius-distance2)/a));
    double cap=z/(k<0.?min(k,-.0001):max(k,.0001));
    double lo=max(0.,mid-half), hi=min(end,mid+half);
    if (k<0.) lo=max(lo,cap); else hi=min(hi,cap);
    return max(0.,hi-lo);
}
void sample(V v,V d,V l,double radius,double end,bool sky) {
    double old=chord(v,d,l,radius,end,false);
    double ref=chord(v,d,unit(l),radius,end,false);
    double now=chord(v,d,unit(l),radius,end,true);
    double cosine=dot(d,unit(l));
    if (1.-cosine*cosine>.0001) {
        tally.normalized=max(tally.normalized,abs(ref-now));
        assert(abs(ref-now)<1e-6);
    }
    if (sky) {
        ++tally.sky;
        assert(now==0.);
    }
    ++tally.n;
    if (now>0.) ++tally.chords;
    tally.original+=abs(old-now);
    tally.peak=max(tally.peak,abs(old-now));
}

void pyramid(V v,V l,double angle,double size) {
    double z=dot(v,l),reach=4.2*size+.04+.26*max(z,0.);
    if (dot(v,v)-z*z/dot(l,l)<=reach*reach) return;
    ++tally.pyramid;
    auto spin=[&](V p) {
        return V{cos(angle)*p.x-sin(angle)*p.z,p.y,sin(angle)*p.x+cos(angle)*p.z};
    };
    V p=spin(v),d=spin(l);
    V normals[]={{0.,.31623,.94868},{.82158,.31623,-.47434},{-.82158,.31623,-.47434}};
    double near=max(0.,(v.y-size)/l.y),far=40.;
    for (V normal:normals) {
        double den=dot(d,normal), num=dot(p,normal)+size;
        double t=num*((den>0.)-(den<0.))/max(.0001,abs(den));
        if (den<0.) near=max(near,t); else far=min(far,t);
    }
    double pen=.026+.20*near;
    double t=std::clamp(.5+.5*(far-near)/pen,0.,1.);
    if (t>0.) ++tally.removed;
    tally.mean+=t*t*(3.-2.*t);
}

int main() {
    std::mt19937 rng(530);
    std::uniform_real_distribution<double> uniform(-1.,1.);
    auto u=[&]() {return uniform(rng);};
    // Component-wise worst-case bounds for orbit and bob animation.
    // Include a 5 cm origin allowance along the vertical and depth axes.
    double solid[][3]={{-.25,2.55,.71},{-.50,2.15,.89},{.02,3.26,.44},{-.47,3.42,.71}};
    double orb[][3]={{.83,2.65,.145},{.58,2.76,.101},{.98,3.18,.173}};
    for (auto& a:solid) assert((a[0]+a[2]+.05)/(a[1]-a[2]-.05)<.38);
    for (auto& a:orb) assert((a[0]+a[2]+.05)/(a[1]-a[2]-.05)<.44);
    assert((.35-.23-.101-.05)/(2.76-.101-.05)>-.02);
    for (int i=0;i<300000;++i) {
        double ph=u(),ph2=u();
        V c[]={{-.64,-.43+.18*ph,-2.55},{.64,-.64-.14*ph,-2.15},
               {1.79,-.23+.25*ph2,-3.26},{-1.96,-.59-.12*ph2,-3.42}};
        V eye={.05*u(),.05*u(),.05*u()};
        V d=unit({u(),u(),i%2?-1.:u()});
        V receiver={5.*u(),i%2?-1.32:1.8*u(),4.*u()-3.};
        for (V l:lights) {
            if (i%30==0) d=unit(l*u()-d*.002);
            if (i==0) d=unit(l);
            if (i==1) d=unit(l)*-1.;
            bool sky=d.y>.20*max(0.,-d.z);
            double end=sky?5.5:2.75*(1.+u());
            for (int j=0;j<4;++j) sample(c[j]-eye,d,l,radii[j],end,sky);
            pyramid(c[1]-receiver,l,u()*3.15,.278);
            pyramid(c[3]-receiver,l,u()*3.15,.22);
        }
    }
    printf("%d queries, %d nonzero chords, %d sky queries, normalized error %.9g m\n",
           tally.n,tally.chords,tally.sky,tally.normalized);
    printf("original mean / peak chord difference %.7g / %.7g m\n",
           tally.original/tally.n,tally.peak);
    printf("%d pyramid rejects, %d soft hits removed, mean visibility difference %.8f\n",
           tally.pyramid,tally.removed,tally.mean/tally.pyramid);
    assert(tally.removed==0 && tally.peak<.10);
    assert(tally.chords>10000 && tally.sky>100000 && tally.pyramid>100000);
}
