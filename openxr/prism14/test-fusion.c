// SPDX-License-Identifier: GPL-2.0-only
// Synthetic measurements exist only in this host test.
#include <assert.h>
#include <stdio.h>
#include "fusion.h"
_Static_assert(sizeof(PosePacket)==48,"pose ABI");
static Fusion f;
static Basis gb;
static const Basis ab={{0,0,1},{0,-1,0},{1,0,0}};
static int64_t t;
static const Vec bias={3,-1,1};
static Vec raw(Basis b,Vec head){
    return vadd(vadd(vmul(b.x,head.x),vmul(b.y,head.y)),vmul(b.z,head.z));
}
static void event(float pitch,Vec rate) {
    t+=1000000;
    Vec up={0,cosf(pitch),-sinf(pitch)};
    Vec measured=vadd(raw(gb,vmul(rate,1.f/scale)),bias);
    accel(&f,raw(ab,vmul(up,990)),t-180000);
    gyro(&f,measured,t);
}
static void hold(float pitch,int ms) {
    for(int i=0;i<ms;++i)event(pitch,(Vec){});
}
static void sweep(float start,float end,float yaw) {
    for(int i=1;i<=500;++i)event(start+(end-start)*i/500.f,(Vec){(end-start)*2,yaw*2,0});
    hold(end,520);
}
static void baseline(void) {
    memset(&f,0,sizeof(f));
    reset(&f,0);
    hold(0,1300);
    assert(f.packet.phase==PITCH_UP && !poseFresh(&f.packet,t));
}
static void calibrate(void) {
    baseline();
    sweep(0,.5f,0);
    assert(f.packet.phase==LEVEL && !poseFresh(&f.packet,t));
    sweep(.5f,0,0);
    assert(f.packet.phase==TURN_LEFT && !poseFresh(&f.packet,t));
    sweep(0,0,.6f);
    assert(f.packet.phase==CENTER && !poseFresh(&f.packet,t));
    sweep(0,0,-.6f);
    assert(f.packet.phase==TRACK && poseFresh(&f.packet,t));
    assert(length(vsub(f.bias,bias))<1.e-5f);
    assert(length(vsub(f.gyroMap.x,gb.x))<.001f);
    assert(length(vsub(f.gyroMap.y,gb.y))<.001f);
    assert(length(vsub(f.gyroMap.z,gb.z))<.001f);
    assert(length(vsub(f.accelMap.y,ab.y))<.001f);
    assert(length(vsub(f.accelMap.x,ab.x))<.001f);
    assert(length(vsub(f.accelMap.z,ab.z))<.001f);
}
static void checks(void) {
    calibrate();
    hold(0,2000);
    assert(f.packet.w>.999999f);
    for(int i=0;i<1000;++i)event(0,(Vec){0,1,0});
    assert(fabsf(f.packet.y-sinf(.5f))<.001f && fabsf(f.packet.w-cosf(.5f))<.001f);
    assert(!poseFresh(&f.packet,t+POSE_MAX_AGE+1));
    assert(!poseFresh(&f.packet,t-1));
    PosePacket p=f.packet;p.w=NAN;
    assert(!poseFresh(&p,t));
    p=f.packet;p.magic=0;
    assert(!poseFresh(&p,t));
    gyro(&f,bias,t);
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
    calibrate();
    for(int i=1;i<=500;++i)event(.001f*i,(Vec){1,0,0});
    assert(fabsf(f.packet.x-sinf(.25f))<.001f);
    hold(.5f,5000);
    assert(fabsf(f.packet.x-sinf(.25f))<.002f);
    t+=50000000;
    event(0,(Vec){});
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
    baseline();
    // Gyro motion without a corresponding gravity change must fail.
    sweep(0,0,.5f);
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
    baseline();
    // Reject an ambiguous diagonal even if its tilt magnitude matches.
    for(int i=1;i<=500;++i)event(.001f*i,(Vec){.7071f,.7071f,0});
    hold(.5f,600);
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
}
int main(void) {
    unsigned count=0;
    const Vec axes[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for(int i=0;i<6;++i)for(int j=0;j<6;++j)if(!dot(axes[i],axes[j])) {
        gb=(Basis){axes[i],axes[j],cross(axes[i],axes[j])};
        checks();
        ++count;
    }
    assert(count==24);
    printf("PASS independent accel axes, 24 gyro axis maps, bias, pitch, yaw, gravity, bad calibration, stale/gapped/duplicate/invalid packets\n");
}
