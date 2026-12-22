// SPDX-License-Identifier: MIT
// Same public Android event queue used by Monado's Android/Cardboard driver.
#pragma once
#include <android/looper.h>
#include <android/sensor.h>
#include <thread>

static bool sensors() {
    auto *manager=ASensorManager_getInstanceForPackage("org.gorevival.xr14.monado");
    CHECK(manager);
    const ASensor *sensor[2]={
        ASensorManager_getDefaultSensor(manager,ASENSOR_TYPE_ACCELEROMETER),
        ASensorManager_getDefaultSensor(manager,ASENSOR_TYPE_GYROSCOPE)
    };
    CHECK(sensor[0] && sensor[1]);
    ALooper *looper=ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    CHECK(looper);
    struct Queue {
        ASensorManager *manager;
        ASensorEventQueue *events;
        ~Queue(){ if(events) ASensorManager_destroyEventQueue(manager,events); }
    } q{manager,ASensorManager_createEventQueue(manager,looper,21,nullptr,nullptr)};
    CHECK(q.events);
    for (auto *s:sensor) {
        CHECK(ASensorEventQueue_enableSensor(q.events,s)>=0);
        CHECK(ASensorEventQueue_setEventRate(q.events,s,std::max(5000,ASensor_getMinDelay(s)))>=0);
    }
    auto boot=[]()->int64_t{
        timespec ts{};
        clock_gettime(CLOCK_BOOTTIME,&ts);
        return int64_t(ts.tv_sec)*1000000000+ts.tv_nsec;
    };
    struct Stats {
        int64_t first=0, last=0, worst=0, gap=0;
        unsigned n=0,bad=0,changed=0;
        double x=0,y=0,z=0,mag=0;
        float prev[3]{};
    } stats[2];
    const int64_t until=boot()+2000000000;
    while(boot()<until) {
        if(ALooper_pollOnce(40,nullptr,nullptr,nullptr)!=21)continue;
        ASensorEvent events[32];
        ssize_t n;
        while((n=ASensorEventQueue_getEvents(q.events,events,32))>0)for(int i=0;i<n;++i){
            auto &e=events[i];
            if(e.type!=ASENSOR_TYPE_ACCELEROMETER && e.type!=ASENSOR_TYPE_GYROSCOPE)continue;
            auto &s=stats[e.type==ASENSOR_TYPE_GYROSCOPE];
            const float x=e.data[0],y=e.data[1],z=e.data[2];
            int64_t lag=boot()-e.timestamp;
            if(lag<0 || e.timestamp<=s.last || !std::isfinite(x+y+z))++s.bad;
            if(!s.first)s.first=e.timestamp;
            if(s.n){
                s.gap=std::max<int64_t>(s.gap,e.timestamp-s.last);
                if(s.prev[0]!=x || s.prev[1]!=y || s.prev[2]!=z)++s.changed;
            }
            s.prev[0]=x;s.prev[1]=y;s.prev[2]=z;
            s.x+=x;s.y+=y;s.z+=z;
            s.mag+=std::sqrt(x*x+y*y+z*z);
            ++s.n;
            s.last=e.timestamp;
            s.worst=std::max(s.worst,lag);
        }
    }
    bool ok=true;
    for(unsigned i=0;i<2;++i) {
        auto &s=stats[i];
        double count=s.n?s.n:1;
        double hz=s.last>s.first?(s.n-1)*1.e9/(s.last-s.first):0;
        NOTE("sensor=%s n=%u changed=%u bad=%u hz=%.2f worst_us=%lld gap_us=%lld xyz=%.4f,%.4f,%.4f mag=%.4f",
            i?"gyro":"accel",s.n,s.changed,s.bad,hz,(long long)(s.worst/1000),(long long)(s.gap/1000),
            s.x/count,s.y/count,s.z/count,s.mag/count);
        if(s.n<200 || s.changed==0 || s.bad || hz<150 || hz>220 ||
            (!i && (s.mag/count<7 || s.mag/count>13)))ok=false;
        if(ASensorEventQueue_disableSensor(q.events,sensor[i])<0)ok=false;
    }
    return ok;
}
