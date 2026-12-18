// SPDX-License-Identifier: GPL-2.0-only
// BMI055 EVT diagnostic. All axis bindings and the bias are volatile.
// RIGHT, UP, BACK form a right-handed head basis in OpenXR coordinates.
#pragma once
#include "pose.h"
#include <string.h>
typedef struct { float x,y,z; } Vec;
typedef struct { Vec x,y,z; } Basis;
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
typedef struct {
    PosePacket packet;
    Vec bias,accel,gyroSum,accelSum,rotation;
    Basis gyroMap,accelMap;
    unsigned still;
    float tilt,turn;
} Fusion;
// Range 0 (2000 deg/s) from the verified gyro control register. Check the
// integrated angle independently against the observed change in gravity.
static const float scale=(2000.f/32768.f)*(3.14159265358979323846f/180.f);
static inline void reset(Fusion *f,int failed) {
    uint32_t n=f->packet.resets+failed;
    memset(f,0,sizeof(*f));
    f->packet=(PosePacket){.magic=POSE_MAGIC,.phase=failed?LOST:SETTLE,.w=1.f,.resets=n};
}
static inline void accel(Fusion *f,Vec v,int64_t when) {
    if(when<=f->packet.accelNs || (f->packet.accelNs && when-f->packet.accelNs>POSE_MAX_AGE)) reset(f,1);
    f->packet.accelNs=when;
    f->accel=v;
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
    int64_t gap=when-p->gyroNs;
    if(gap<=0 || (p->gyroNs && gap>POSE_MAX_AGE) || (p->accelNs && when-p->accelNs>POSE_MAX_AGE)) {
        reset(f,1);
        return;
    }
    p->gyroNs=when;
    if(!p->accelNs || !p->samples++){return;}
    float dt=(float)gap*1.e-9f;
    Vec rate=vmul(vsub(raw,f->bias),scale);
    if(p->phase==TRACK) {
        integrate(f,fromRaw(f->gyroMap,rate),dt);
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
