#include <jni.h>
#include "gpuweb.h"
extern "C" void *__real_dlopen(const char*,int);
extern "C" void *__wrap_dlopen(const char *s,int f){
    if(s && !strcmp(s,"libvulkan.so")) s="libgo_vk.so";
    DAWNLOG("Dawn dlopen %s",s?s:"main");
    return __real_dlopen(s,f);
}
extern "C" JNIEXPORT void JNICALL Java_org_gorevival_dawnproof_Main_go(JNIEnv*,jclass,jboolean vulkan){
    DawnState state;
    bool ready=state.start(vulkan?WGPUBackendType_Vulkan:WGPUBackendType_OpenGLES);
    DAWNLOG("Dawn device ready=%d, EGL=%p", ready,eglGetCurrentContext());
    if(ready){ Fixture f(state); f.all(); GpuWeb{f}.run(); }
    state.stop();
    DAWNLOG("Dawn shutdown");
}
