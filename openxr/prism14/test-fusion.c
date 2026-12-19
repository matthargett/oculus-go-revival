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
static Vec undo(Basis m,Vec y) {
    Vec a=cross(m.y,m.z),b=cross(m.z,m.x),c=cross(m.x,m.y);
    return vmul(vadd(vadd(vmul(a,y.x),vmul(b,y.y)),vmul(c,y.z)),1.f/dot(m.x,a));
}
static void pacificEvent(Vec up,Vec rate) {
    Vec g=undo(pacificAccel,vmul(up,1024.f));
    t+=1000000;
    accel(&f,vadd(g,vmul(pacificAccelOffset,1024.f/9.807f)),t-100000);
    gyro(&f,vadd(bias,undo(pacificGyro,vmul(rate,1.f/scale))),t);
}
static void pacificInit(void) {
    f=(Fusion){.pacific=1};
    reset(&f,0);
}
static void pacificCheck(void) {
    const Vec up={0,1,0},zero={};
    pacificInit();
    // Neither time alone nor repeated samples on just one stream count.
    for(int i=0;i<2000;++i)gyro(&f,bias,t+=1000000);
    assert(!poseFresh(&f.packet,t));
    for(int i=0;i<2000;++i)pacificEvent(zero,zero);
    for(int i=0;i<2000;++i)pacificEvent(up,(Vec){0,1,0});
    assert(!f.calibrated);
    for(int i=0;i<2100;++i)pacificEvent(up,(Vec){0,(i%2?.012f:-.012f),0});
    assert(!f.calibrated); // Mean rate is nearly zero, variance too high.
    for(int i=0;i<2100;++i)pacificEvent((Vec){(i%2?.12f:-.12f),1,0},zero);
    assert(!f.calibrated);
    pacificInit();
    for(int i=0;i<980;++i)pacificEvent(up,zero);
    assert(!f.calibrated);
    t+=30000000;
    for(int i=0;i<100;++i)pacificEvent(up,zero);
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
    for(int i=0;i<980;++i)pacificEvent(up,zero);
    assert(poseFresh(&f.packet,t) && f.packet.w>.99999f);
    assert(length(vsub(f.bias,bias))<.001f);

    // A positive local Y rotation looks left. Do not integrate the gap.
    for(int i=0;i<500;++i)pacificEvent(up,(Vec){0,1,0});
    assert(fabsf(f.packet.y-sinf(.25f))<.001f);
    t+=100000000;
    pacificEvent(up,(Vec){0,1,0});
    assert(f.packet.phase==LOST && !poseFresh(&f.packet,t));
    for(int i=0;i<31;++i)pacificEvent(up,zero);
    assert(!poseFresh(&f.packet,t));
    pacificEvent(up,zero);
    assert(poseFresh(&f.packet,t) && fabsf(f.packet.y-sinf(.25f))<.001f);
    gyro(&f,bias,t-1);
    assert(!poseFresh(&f.packet,t));
    for(int i=0;i<33;++i)pacificEvent(up,zero);
    assert(poseFresh(&f.packet,t));
    accel(&f,up,f.packet.accelNs);
    assert(!poseFresh(&f.packet,t));
    for(int i=0;i<33;++i)pacificEvent(up,zero);
    assert(poseFresh(&f.packet,t));
    for(int i=0;i<100;++i)gyro(&f,bias,t+=1000000);
    assert(!poseFresh(&f.packet,t));

    // Start tilted. Gravity agrees with the pitch, then with a right roll.
    pacificInit();
    for(int i=0;i<1200;++i)pacificEvent((Vec){0,cosf(.3f),-sinf(.3f)},zero);
    assert(poseFresh(&f.packet,t) && fabsf(f.packet.x-sinf(.15f))<.001f);
    for(int i=0;i<300;++i)pacificEvent(up,(Vec){-1,0,0});
    for(int i=0;i<500;++i)pacificEvent(up,(Vec){0,0,-1});
    for(int i=0;i<2000;++i)pacificEvent((Vec){-sinf(.5f),cosf(.5f),0},zero);
    assert(fabsf(f.packet.z+sinf(.25f))<.001f);

    // Nominal builds use prior EVT means. Private builds use zero tilt
    // and that headset's trim, as offsets can differ across units.
    pacificInit();
#ifdef PACIFIC_CALIBRATION
    Vec flat=vadd(undo(pacificAccel,(Vec){0,1024,0}),vmul(pacificAccelOffset,1024.f/9.807f));
#else
    Vec flat={-35,-974,-63};
#endif
    for(int i=0;i<1500;++i) {
        t+=1000000;
        accel(&f,vadd(flat,(Vec){0,i%2?4:-4,0}),t-100000);
        gyro(&f,(Vec){3,i%2?1:-1,1},t);
    }
    assert(poseFresh(&f.packet,t) && f.packet.w>.995f);
    Vec g=fromRaw(f.accelMap,f.accel);
    assert(g.y>950 && g.y<1080);
#ifndef PACIFIC_CALIBRATION
    assert(g.x<0 && g.z>0);
    assert(f.packet.x<0 && f.packet.z<0);
#endif
    for(int i=0;i<500;++i) {
        t+=1000000;
        accel(&f,flat,t-100000);
        gyro(&f,(Vec){3,-939,1},t);
    }
    assert(fabsf(f.packet.y-sinf(.25f))<.03f);
    printf("PASS Pacific stationary startup, noise rejection, axis signs, roll, gravity and stream recovery\n");
}
static void driftCheck(void) {
    const TempPoint table[]={{20,{1,1,1}},{22,{2,-1,0}},{25,{0,2,3}}};
    assert(offsetAt(table,3,10).x==1 && offsetAt(table,3,40).z==3);
    assert(offsetAt(table,3,21).y==0 && offsetAt(table,3,23).z==1);
    const Vec up={0,1,0};
    pacificInit();
    for(int i=0;i<1002;++i)pacificEvent(up,(Vec){});
    assert(f.calibrated);
    const float rad=.01745329252f;
    // A slow turn from an established baseline must still integrate.
    for(int i=0;i<30000;++i)pacificEvent(up,(Vec){0,.10f*rad,0});
    float turn=2*asinf(f.packet.y)/rad;
    assert(fabsf(turn-3.f)<.003f && !f.trims);
    assert(f.reason && !strcmp(f.reason,"turn") && f.rejects==30);
    // At rest, inject a 0.03 deg/s residual error for 60 s.
    pacificInit();
    for(int i=0;i<1002;++i)pacificEvent(up,(Vec){});
    for(int i=0;i<60000;++i)pacificEvent(up,(Vec){0,.03f*rad,0});
    float drift=2*asinf(f.packet.y)/rad;
    assert(f.trims>=50 && fabsf(drift)<.13f);
    printf("PASS 0.10 deg/s over 30 s = %.5f deg; injected 1.8 deg drift became %.5f deg\n",turn,drift);
#ifdef PACIFIC_THERMAL
    static const TempPoint real[]=PACIFIC_THERMAL;
    const int n=sizeof(real)/sizeof(*real);
    pacificInit();
    Vec start=offsetAt(real,n,30);
    for(int i=0;i<60000;++i) {
        int8_t code=14+i/2500;
        Vec delta=vsub(offsetAt(real,n,23+.5f*code),start);
        Vec raw=vadd(bias,vmul(delta,1.f/scale));
        Vec corrected=compensate(&f,raw,code);
        if((i%2500)==2499)assert(length(vsub(corrected,bias))<.05f);
    }
    printf("PASS factory thermal compensation 30 to 41.5 C\n");
#endif
}
static void quietCheck(void) {
    const Vec up={0,1,0};
    const float rad=.01745329252f;
    pacificInit();
    for(int i=0;i<1002;++i)pacificEvent(up,(Vec){});
    // Raw RMS of 6 gyro counts and ~31 accel counts exceeds the old
    // quiet thresholds, but the means stay consistent between blocks.
    for(int i=0;i<60000;++i) {
        float sign=i%2?1.f:-1.f;
        pacificEvent((Vec){0,1+.03f*sign,0},(Vec){0,.03f*rad+6*scale*sign,0});
    }
    float drift=2*asinf(f.packet.y)/rad;
    assert(f.trims==60 && !f.rejects && fabsf(drift)<.11f);
    assert(f.reason && !strcmp(f.reason,"accepted"));
    // Sensor motion still integrates even when a window is rejected.
    Vec saved=f.bias;
    float y=f.packet.y;
    for(int i=0;i<1000;++i)
        pacificEvent(up,(Vec){0,(i<200?9.f:0)*scale,0});
    assert(!strcmp(f.reason,"gyro-spread") && f.packet.y>y);
    for(int i=0;i<1000;++i)
        pacificEvent((Vec){i<200?.08f:0,1,0},(Vec){});
    assert(!strcmp(f.reason,"accel-spread"));
    pacificEvent(up,(Vec){1,0,0});
    assert(!strcmp(f.reason,"motion"));
    pacificEvent((Vec){},(Vec){});
    assert(!strcmp(f.reason,"acceleration"));
    assert(length(vsub(saved,f.bias))==0);
    printf("PASS vibration + drift %.5f deg, block scatter and motion rejections\n",drift);
}
int main(void) {
    quietCheck();
    driftCheck();
    pacificCheck();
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
