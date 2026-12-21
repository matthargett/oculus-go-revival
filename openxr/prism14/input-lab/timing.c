// Probe-only, LineageOS 21 private ANativeWindow ABI. Producer GL thread only.
// SPDX-License-Identifier: GPL-2.0-only
#include <android/native_window_jni.h>
#include <jni.h>
#include <string.h>
#include <stdint.h>
#include <android/log.h>
#include <android/api-level.h>
#include <time.h>
typedef int (*Perform)(ANativeWindow*,int,...);
typedef int (*Query)(const ANativeWindow*,int,int*);
static ANativeWindow *window;
static Perform perform;
static int present;
#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"PrismHome",__VA_ARGS__)
JNIEXPORT jlong JNICALL Java_org_gorevival_xr14_home_Home_begin(JNIEnv *env,jclass c,jobject surface){
    if (sizeof(void*)!=8 || android_get_device_api_level()!=34)return 0;
    ANativeWindow *w=ANativeWindow_fromSurface(env,surface);
    if (!w)return 0;
    if(w!=window){
        if(window)ANativeWindow_release(window);
        window=NULL;
        uint32_t header[2]; memcpy(header,w,8);
        if(header[0]!=0x5f776e64||header[1]!=192){ANativeWindow_release(w);return 0;}
        Query query;
        memcpy(&query,(const char*)w+144,8);memcpy(&perform,(const char*)w+152,8);
        if(!query || !perform || perform(w,25,1)){ANativeWindow_release(w);return 0;}
        int flag=0;
        window=w;present=!query(window,18,&flag)&&flag;
        LOG("INPUT_ENABLE present=%d",present);
    }else ANativeWindow_release(w);
    // Resizing a GLSurfaceView may reconnect the same ANativeWindow. Android
    // resets mEnableFrameTimestamps on disconnect. Re-enabling is idempotent.
    if (perform(window,25,1))return 0;
    uint64_t id=0;
    return perform(w,24,&id)?0:(jlong)id;
}
JNIEXPORT void JNICALL Java_org_gorevival_xr14_home_Home_end(JNIEnv *env,jclass c,jlong id,jint seq){
    if (!window || id<=0)return;
    long t[9]={0};
    int rc=perform(window,27,(uint64_t)id,t,t+1,t+2,t+3,t+4,t+5,present?t+6:NULL,t+7,t+8);
    LOG("INPUT_POST %d %ld %d %ld %ld %ld %ld %ld %ld",seq,(long)id,rc,t[0],t[1],t[2],t[3],t[4],t[6]);
}
JNIEXPORT void JNICALL Java_org_gorevival_xr14_home_Home_closeProbe(JNIEnv *env,jclass c){
    if(window)ANativeWindow_release(window);
    window=NULL;
}
