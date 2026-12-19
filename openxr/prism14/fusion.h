// SPDX-License-Identifier: GPL-2.0-only
// Pacific BMI055 EVT diagnostic. No per-unit calibration is persisted.
// RIGHT, UP, BACK form a right-handed head basis in OpenXR coordinates.
#pragma once
#include "pose.h"
#include <string.h>
typedef struct { float x,y,z; } Vec;
typedef struct { Vec x,y,z; } Basis;
// The optional private header defines PACIFIC_* initializer constants.
// Both matrices are row-major. Offset is applied in raw sensor axes.
#ifdef PACIFIC_CALIBRATION
#include PACIFIC_CALIBRATION
#else
#define PACIFIC_GYRO {{1,0,0},{0,-1,0},{0,0,-1}}
#define PACIFIC_ACCEL {{1,0,0},{0,-1,0},{0,0,-1}}
#define PACIFIC_ACCEL_OFFSET {0,0,0}
#endif
static const Basis pacificGyro=PACIFIC_GYRO,pacificAccel=PACIFIC_ACCEL;
static const Vec pacificAccelOffset=PACIFIC_ACCEL_OFFSET; // m/s^2
static inline Vec vadd(Vec a,Vec b){ return (Vec){a.x+b.x,a.y+b.y,a.z+b.z}; }
static inline Vec vmul(Vec a,float t){ return (Vec){a.x*t,a.y*t,a.z*t}; }
static inline Vec vsub(Vec a,Vec b){ return vadd(a,vmul(b,-1)); }
static inline float dot(Vec a,Vec b){ return a.x*b.x+a.y*b.y+a.z*b.z; }
static inline float length(Vec a){ return sqrtf(dot(a,a)); }
static inline Vec unit(Vec a){ float n=length(a);return n>1e-6f?vmul(a,1/n):(Vec){}; }
static inline Vec cross(Vec a,Vec b) {
    return (Vec){a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
static inline Vec fromRaw(Basis basis,Vec raw){
    return (Vec){dot(basis.x,raw),dot(basis.y,raw),dot(basis.z,raw)};
}
static inline Vec snapped(Vec a) {
    // Require an unambiguous observed axis within 12 degrees. No fallback.
    a=unit(a);
    return (Vec){roundf(a.x)* (fabsf(a.x)>.978f),
                 roundf(a.y)* (fabsf(a.y)>.978f),
                 roundf(a.z)* (fabsf(a.z)>.978f)};
}
enum {BLOCK_SAMPLES=200, QUIET_BLOCKS=5};
typedef struct {
    PosePacket packet;
    Vec bias,accel,gyroSum,accelSum,rotation;
    Basis gyroMap,accelMap;
    unsigned still;
    float tilt,turn;
    // The Pacific v1.1 sensor pair has a known mount. Other boards must
    // not opt in. The supervised path remains an independent cross-check.
    int pacific,calibrated;
    float gyroEnergy,accelEnergy;
    int64_t stillStart;
    float temperature;
    Vec referenceBias;
    int haveTemperature;
    unsigned trims;
    Vec blockGyro[QUIET_BLOCKS],blockAccel[QUIET_BLOCKS];
    float gyroSpread,accelSpread,deltaCounts;
    const char *reason;
    unsigned rejects;
} Fusion;
// Range 0 (2000 deg/s) from the verified gyro control register. Check the
// integrated angle independently against the observed change in gravity.
static const float scale=(2000.f/32768.f)*(3.14159265358979323846f/180.f);
typedef struct {float c; Vec offset;} TempPoint;
static inline Vec offsetAt(const TempPoint *p,int n,float c) {
    if(c<=p[0].c)return p[0].offset;
    for(int i=1;i<n;++i)if(c<p[i].c) {
        float t=(c-p[i-1].c)/(p[i].c-p[i-1].c);
        return vadd(p[i-1].offset,vmul(vsub(p[i].offset,p[i-1].offset),t));
    }
    return p[n-1].offset;
}
static inline Vec compensate(Fusion *f,Vec raw,int8_t sensorTemperature) {
    // The seventh byte of the gyro payload changes in half-degree steps.
    // Smooth over ~0.5 s at 1 kHz so quantization doesn't steer the pose.
    float c=23.f+.5f*sensorTemperature;
    f->temperature=f->haveTemperature?f->temperature+(c-f->temperature)/512.f:c;
#ifdef PACIFIC_THERMAL
    static const TempPoint table[]=PACIFIC_THERMAL;
    Vec b=offsetAt(table,sizeof(table)/sizeof(*table),f->temperature);
    if(!f->haveTemperature)f->referenceBias=b;
    // The stationary startup measures absolute bias. Subtract only the
    // change in factory bias since startup, in raw chip coordinates.
    if(f->pacific)raw=vsub(raw,vmul(vsub(b,f->referenceBias),1.f/scale));
#endif
    f->haveTemperature=1;
    return raw;
}
static inline void reset(Fusion *f,int failed) {
    uint32_t n=f->packet.resets+failed;
    int pacific=f->pacific;
    memset(f,0,sizeof(*f));
    f->pacific=pacific;
    f->packet=(PosePacket){.magic=POSE_MAGIC,.phase=failed?LOST:SETTLE,.w=1.f,.resets=n};
}
static inline void discontinuity(Fusion *f) {
    if(!f->calibrated){reset(f,1);return;}
    // Never integrate across a missing interval. Retain the last attitude
    // and calibrated bias for reacquisition. Lost yaw is unobservable.
    PosePacket *p=&f->packet;
    p->gyroNs=p->accelNs=0;
    p->phase=LOST;
    ++p->resets;
    f->still=0;
    f->reason="gap";
}
static inline void accel(Fusion *f,Vec v,int64_t when) {
    if(when<=f->packet.accelNs) {discontinuity(f);return;}
    if(f->packet.accelNs && when-f->packet.accelNs>POSE_MAX_AGE) discontinuity(f);
    f->packet.accelNs=when;
    f->accel=f->pacific?vsub(v,vmul(pacificAccelOffset,1024.f/9.807f)):v;
}
static inline Vec robustMean(const Vec *blocks,float *spread) {
    Vec lo=blocks[0],hi=lo,sum=lo;
    for(int i=1;i<QUIET_BLOCKS;++i) {
        Vec b=blocks[i];
        sum=vadd(sum,b);
        lo=(Vec){fminf(lo.x,b.x),fminf(lo.y,b.y),fminf(lo.z,b.z)};
        hi=(Vec){fmaxf(hi.x,b.x),fmaxf(hi.y,b.y),fmaxf(hi.z,b.z)};
    }
    Vec center=vmul(vsub(vsub(sum,lo),hi),1.f/(QUIET_BLOCKS-2));
    float energy=0;
    for(int i=0;i<QUIET_BLOCKS;++i) {
        Vec d=vsub(blocks[i],center);
        energy+=dot(d,d);
    }
    *spread=sqrtf(energy/QUIET_BLOCKS);
    return center;
}
static inline void trimPacific(Fusion *f,Vec raw) {
    // The reader integrates every gyro sample. Block averaging here is
    // exclusively for bias learning. Reject fast motion immediately.
    float aa=dot(f->accel,f->accel);
    if(dot(raw,raw)>50*50 || aa<850*850 || aa>1170*1170) {
        if(f->still)++f->rejects;
        f->still=0;
        f->reason=dot(raw,raw)>50*50?"motion":"acceleration";
        return;
    }
    if(!f->still)f->stillStart=f->packet.gyroNs;
    unsigned block=f->still/BLOCK_SAMPLES;
    if(!(f->still%BLOCK_SAMPLES))f->gyroSum=f->accelSum=(Vec){};
    f->gyroSum=vadd(f->gyroSum,raw);
    f->accelSum=vadd(f->accelSum,f->accel);
    if(++f->still%BLOCK_SAMPLES)return;
    f->blockGyro[block]=vmul(f->gyroSum,1.f/BLOCK_SAMPLES);
    f->blockAccel[block]=vmul(f->accelSum,1.f/BLOCK_SAMPLES);
    if(block+1<QUIET_BLOCKS)return;
    f->still=0;
    Vec base=robustMean(f->blockGyro,&f->gyroSpread);
    Vec gravity=robustMean(f->blockAccel,&f->accelSpread);
    Vec delta=vsub(base,f->bias);
    f->deltaCounts=length(delta);
    int64_t span=f->packet.gyroNs-f->stillStart;
    if(span<850000000 || span>1300000000)f->reason="cadence";
    else if(length(gravity)<900 || length(gravity)>1120)f->reason="gravity";
    else if(f->accelSpread>15)f->reason="accel-spread";
    else if(f->gyroSpread>1.8f)f->reason="gyro-spread";
    else if(f->deltaCounts>=1.f)f->reason="turn";
    else {
        f->bias=vadd(f->bias,vmul(delta,.30f));
        f->reason="accepted";
        ++f->trims;
        return;
    }
    ++f->rejects;
}
static inline void settlePacific(Fusion *f,Vec raw) {
    // Stationary start. Tolerate occasional noise, reject non-gravitational
    // acceleration, implausible bias and shaky windows. 1 g = 1024 counts.
    float gg=dot(raw,raw),aa=dot(f->accel,f->accel);
    if(gg>50*50 || aa<850*850 || aa>1170*1170) {f->still=0;return;}
    PosePacket *p=&f->packet;
    if(!f->still) {
        f->stillStart=p->gyroNs;
        f->accelSum=f->gyroSum=(Vec){};
        f->accelEnergy=f->gyroEnergy=0;
    }
    f->gyroSum=vadd(f->gyroSum,raw);
    f->accelSum=vadd(f->accelSum,f->accel);
    f->accelEnergy+=aa;
    f->gyroEnergy+=gg;
    if(++f->still<900 || p->gyroNs-f->stillStart<1000000000LL)return;
    float inv=1.f/f->still;
    f->still=0;
    Vec bias=vmul(f->gyroSum,inv),gravity=vmul(f->accelSum,inv);
    float gyroVariance=f->gyroEnergy*inv-dot(bias,bias);
    float accelVariance=f->accelEnergy*inv-dot(gravity,gravity);
    if(dot(bias,bias)>12*12 || gyroVariance>7*7 ||
       accelVariance>35*35 || length(gravity)<900 ||
       length(gravity)>1120)return;
    // Gravity alone cannot determine the polarity of either yaw axis.
    Vec up=unit(fromRaw(pacificAccel,gravity));
    // Shortest rotation from measured local up to world +Y. The upside
    // down singularity has no unique axis, wait for an upright start.
    if(up.y<-.99f)return;
    Vec axis=cross(up,(Vec){0,1,0});
    float w=1+up.y, s=1.f/sqrtf(dot(axis,axis)+w*w);
    p->x=axis.x*s;p->y=axis.y*s;p->z=axis.z*s;p->w=w*s;
    f->bias=bias;
    f->gyroMap=pacificGyro;
    f->accelMap=pacificAccel;
    f->calibrated=1;
    p->phase=TRACK;
}
static inline void integrate(Fusion *f,Vec omega,float dt) {
    PosePacket *p=&f->packet;
    Vec v={p->x,p->y,p->z};
    // Gravity-only complementary correction. Reject high acceleration and
    // vigorous movement. Gravity cannot anchor yaw.
    Vec a=fromRaw(f->accelMap,f->accel);
    float g=length(a);
    if(g>900 && g<1120 && dot(omega,omega)<.16f) {
        Vec up={2*(v.x*v.y+p->w*v.z),1-2*(v.x*v.x+v.z*v.z),2*(v.y*v.z-p->w*v.x)};
        omega=vadd(omega,vmul(cross(unit(a),up),.35f));
    }
    Vec half=vmul(omega,.5f*dt);
    float w=p->w-dot(v,half);
    v=vadd(v,vadd(vmul(half,p->w),cross(v,half)));
    float s=1.f/sqrtf(w*w+dot(v,v));
    p->w=w*s;p->x=v.x*s;p->y=v.y*s;p->z=v.z*s;
}
static inline int advance(Fusion *f,Vec mean,Vec gravity) {
    PosePacket *p=&f->packet;
    Vec a=unit(gravity);
    float angle=length(f->rotation);
    if(p->phase==SETTLE || p->phase==LOST) {
        f->bias=mean;
        f->accelMap.y=a;
        p->phase=PITCH_UP;
        return 1;
    }
    if(angle<.20f)return 1; // no requested movement yet
    float cosine=dot(a,f->accelMap.y);
    if(angle>1.25f || angle<.28f)return 0;
    if(p->phase==PITCH_UP) {
        Vec right=cross(a,f->accelMap.y);
        float tilt=atan2f(length(right),cosine);
        if(tilt<.28f || fabsf(tilt-angle)>.10f)return 0;
        f->gyroMap.x=snapped(f->rotation);
        if(length(f->gyroMap.x)<.99f)return 0;
        f->accelMap.x=unit(right);
        f->accelMap.z=cross(f->accelMap.x,f->accelMap.y);
        f->tilt=angle;
        p->phase=LEVEL;
    } else {
        if(cosine<.99f)return 0;
        if(p->phase==LEVEL) {
            if(dot(f->gyroMap.x,unit(f->rotation))>-.97f || fabsf(f->tilt-angle)>.14f)return 0;
            p->phase=TURN_LEFT;
        } else if(p->phase==TURN_LEFT) {
            f->gyroMap.y=snapped(f->rotation);
            if(length(f->gyroMap.y)<.99f || fabsf(dot(f->gyroMap.x,f->gyroMap.y))>.01f)return 0;
            f->gyroMap.z=cross(f->gyroMap.x,f->gyroMap.y);
            f->turn=angle;
            p->phase=CENTER;
        } else if(p->phase==CENTER) {
            if(dot(f->gyroMap.y,unit(f->rotation))>-.97f || fabsf(f->turn-angle)>.14f)return 0;
            p->phase=TRACK;
        }
    }
    return 1;
}
static inline void gyro(Fusion *f,Vec raw,int64_t when) {
    PosePacket *p=&f->packet;
    if(when<=p->gyroNs || (p->gyroNs && when-p->gyroNs>POSE_MAX_AGE) ||
       (p->accelNs && (when-p->accelNs>POSE_MAX_AGE || p->accelNs-when>POSE_MAX_AGE))) {
        discontinuity(f);
        return;
    }
    int64_t gap=p->gyroNs?when-p->gyroNs:0;
    p->gyroNs=when;
    if(!p->accelNs || !gap)return;
    ++p->samples;
    if(f->pacific && !f->calibrated) {settlePacific(f,raw);return;}
    float dt=(float)gap*1.e-9f;
    Vec rate=vmul(vsub(raw,f->bias),scale);
    if(p->phase==TRACK || f->calibrated) {
        integrate(f,fromRaw(f->gyroMap,rate),dt);
        // Require a run of contiguous pairs before resuming. This is
        // longer than the maximum permitted age of either stream.
        if(p->phase==LOST) {
            if(++f->still>=32) {p->phase=TRACK;f->still=0;}
        } else if(f->pacific)trimPacific(f,raw);
        return;
    }
    if(p->phase!=SETTLE && p->phase!=LOST && (length(rate)>.02f || f->still<300))
        f->rotation=vadd(f->rotation,vmul(rate,dt));
    float norm=length(f->accel);
    if(length(rate)>.02f || norm<850 || norm>1170) {
        f->still=0;
        f->accelSum=f->gyroSum=(Vec){};
        return;
    }
    f->gyroSum=vadd(f->gyroSum,raw);
    f->accelSum=vadd(f->accelSum,f->accel);
    unsigned need=(p->phase==SETTLE || p->phase==LOST)?1000:450;
    if(++f->still<need)return;
    unsigned stage=p->phase;
    if(!advance(f,vmul(f->gyroSum,1.f/need),vmul(f->accelSum,1.f/need))) {
        reset(f,1);
        return;
    }
    if(stage!=p->phase || length(f->rotation)<.05f)f->rotation=(Vec){};
    f->still=0;
    f->accelSum=f->gyroSum=(Vec){};
}
