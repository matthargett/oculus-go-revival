// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <time.h>
#include <stdlib.h>

namespace prism {
extern bool inspectEyes;
static bool scaled;

static bool readSettings(ANativeActivity *activity, Quality &qualityOut) {
    JNIEnv *env;
    if (activity->vm->GetEnv(reinterpret_cast<void **>(&env),JNI_VERSION_1_6)!=JNI_OK) return false;
    const jmethodID getIntent=env->GetMethodID(env->GetObjectClass(activity->clazz),
                                               "getIntent","()Landroid/content/Intent;");
    if (!getIntent) return false;
    const jobject intent=env->CallObjectMethod(activity->clazz,getIntent);
    if (!intent || env->ExceptionCheck()) return false;
    const jmethodID extra=env->GetMethodID(env->GetObjectClass(intent),"getIntExtra","(Ljava/lang/String;I)I");
    if (!extra) return false;
    auto read=[&](const char *key,const char *property,int fallback){
        char value[PROP_VALUE_MAX]{};
        if (property) __system_property_get(property,value);
        return env->CallIntMethod(intent,extra,env->NewStringUTF(key),decimal(value,fallback));
    };
    int source=read("inner","debug.go.ffr",1280);
    int center=read("center","debug.go.center",10);
    int linear=read("linear",nullptr,0), check=read("check",nullptr,0);
    if (env->ExceptionCheck() || (linear&~1) || (check&~1)) return false;
    inspectEyes=check;
    scaled=linear;
    char ffr[16],density[16];
    snprintf(ffr,sizeof(ffr),"%d",source);
    snprintf(density,sizeof(density),"%d",center);
    return quality(qualityOut,"1280","1440",ffr,density);
}

// Keep application throughput separate from display presentation.
struct Window {
    int64_t first, start, prev, maximum;
    unsigned intervals;
    bool finished(unsigned frames) {
        if (inspectEyes) return frames>=30;
        timespec time{};
        clock_gettime(CLOCK_MONOTONIC,&time);
        int64_t now=time.tv_sec*1000000000LL+time.tv_nsec;
        if (!first) first=now;
        if (now-first<5000000000LL) return false;
        if (!start) {
            start=prev=now;
            LOG("PrismWindow start_ns=%lld",(long long)start);
            return false;
        }
        ++intervals;
        if (now-prev>maximum) maximum=now-prev;
        prev=now;
        if (now-start<10000000000LL) return false;
        LOG("PrismWindow end_ns=%lld intervals=%u ms=%.3f fps=%.3f max_ms=%.3f",
            (long long)now,intervals,double(now-start)/1e6,1e9*intervals/double(now-start),maximum/1e6);
        return true;
    }
};
} // namespace prism
