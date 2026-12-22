// SPDX-License-Identifier: Apache-2.0
#include <android/log.h>
#include <array>
#include <cmath>
#include <ctime>
#include <jni.h>
#include <unistd.h>
#include "head_tracker.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"GoCardboard",__VA_ARGS__)

extern "C" JNIEXPORT jboolean JNICALL
Java_org_gorevival_xr14_cardboard_Probe_probe(JNIEnv*,jclass){
    LOG("begin");
    cardboard::HeadTracker tracker;
    bool ok=true;
    for(int pass=0;pass<2;pass++){
        tracker.Resume();
        usleep(500000);
        unsigned good=0,changing=0;
        float largest=0;
        std::array<float,4> previous{};
        for(int i=0;i<120;++i){
            timespec t{};
            clock_gettime(CLOCK_BOOTTIME,&t);
            std::array<float,3> position{};
            std::array<float,4> q{};
            tracker.GetPose(int64_t(t.tv_sec)*1000000000+t.tv_nsec,kLandscapeLeft,position,q);
            float norm=0;
            for(float x:q)norm+=x*x;
            if(std::isfinite(norm) && std::abs(norm-1.f)<.0001f)++good;
            if(i && q!=previous)++changing;
            largest=std::max(largest,std::abs(norm-1.f));
            previous=q;
            usleep(8000);
        }
        tracker.Pause();
        LOG("run=%d samples=120 unit=%u changing=%u worst_norm2=%.9g last=%.5f,%.5f,%.5f,%.5f",
            pass,good,changing,largest,previous[0],previous[1],previous[2],previous[3]);
        ok=ok && good==120 && changing>60;
        usleep(80000);
    }
    LOG("finished pass=%d",ok);
    return ok;
}
