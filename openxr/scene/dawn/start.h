#pragma once
#include <android/log.h>
#include <dawn/webgpu.h>
#include <dawn/native/OpenGLBackend.h>
#include <EGL/egl.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <dlfcn.h>
#include <cstring>
#include <atomic>
#define DAWNLOG(...) __android_log_print(ANDROID_LOG_INFO,"GoDawn",__VA_ARGS__)
#define MSG(v) int((v).length), ((v).data ? (v).data : "")
// Dawn toggle names from a system property, separated by commas.
struct DawnToggleList {
    char text[PROP_VALUE_MAX]{};
    const char *names[16]{};
    size_t count=0;
    explicit DawnToggleList(const char *property) {
        __system_property_get(property,text);
        for (char *p=text; *p && count<16;) {
            names[count++]=p;
            while (*p && *p!=',') ++p;
            if (*p) *p++=0;
        }
    }
};
struct DawnState {
    WGPUInstance instance{};
    WGPUAdapter adapter{};
    WGPUDevice device{};
    WGPUQueue queue{};
    bool adapted=false, created=false;
    std::atomic<int> errors{0};
#ifdef PRISM_DAWN_VULKAN_ONLY
    // Fold the unselected backend away in the standalone probe. No libEGL is loaded.
    __attribute__((always_inline))
#endif
    bool start(WGPUBackendType backend, dawn::native::opengl::EGLGetProcProc get=eglGetProcAddress) {
        DAWNLOG("Dawn begin backend %d", backend);
        instance = wgpuCreateInstance(nullptr);
        if (!instance) return false;
        WGPURequestAdapterOptions o=WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
        o.backendType=backend;
        o.featureLevel=WGPUFeatureLevel_Compatibility;
        dawn::native::opengl::RequestAdapterOptionsGetGLProc gl;
        gl.getProc = get;
        if (backend==WGPUBackendType_OpenGLES) {
            gl.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (!eglInitialize(gl.display, nullptr, nullptr)) return false;
            o.nextInChain=reinterpret_cast<WGPUChainedStruct*>(&gl);
        }
        WGPURequestAdapterCallbackInfo acb=WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
        acb.mode=WGPUCallbackMode_AllowProcessEvents;
        acb.userdata1=this;
        acb.callback=[](WGPURequestAdapterStatus s, WGPUAdapter a, WGPUStringView msg, void *user, void*){
            DAWNLOG("RequestAdapter %d %.*s", s, MSG(msg));
            auto& self=*static_cast<DawnState*>(user);
            self.adapter=a; self.adapted=true;
        };
        wgpuInstanceRequestAdapter(instance,&o,acb);
        for (int i=0; !adapted && i<2000; ++i) { wgpuInstanceProcessEvents(instance); usleep(1000); }
        if (!adapter) return false;
        WGPUAdapterInfo info=WGPU_ADAPTER_INFO_INIT;
        if (wgpuAdapterGetInfo(adapter,&info)==WGPUStatus_Success) {
            DAWNLOG("Adapter %.*s %.*s %.*s", MSG(info.vendor), MSG(info.device), MSG(info.description));
            wgpuAdapterInfoFreeMembers(info);
        }
        WGPUDeviceDescriptor d=WGPU_DEVICE_DESCRIPTOR_INIT;
        d.uncapturedErrorCallbackInfo.userdata1=this;
        d.uncapturedErrorCallbackInfo.callback=[](WGPUDevice const*, WGPUErrorType t, WGPUStringView msg,void *user,void*){
            DAWNLOG("GPU error %d %.*s",t,MSG(msg));
            ++static_cast<DawnState*>(user)->errors;
        };
        d.deviceLostCallbackInfo.mode=WGPUCallbackMode_AllowProcessEvents;
        d.deviceLostCallbackInfo.callback=[](WGPUDevice const*, WGPUDeviceLostReason t,WGPUStringView msg,void*,void*){
            DAWNLOG("Device lost %d %.*s",t,MSG(msg));
        };
        // Per-device overrides for measurements. They apply to this process only.
        DawnToggleList on("debug.go.dawn_on"), off("debug.go.dawn_off");
        WGPUDawnTogglesDescriptor toggles=WGPU_DAWN_TOGGLES_DESCRIPTOR_INIT;
        toggles.enabledToggleCount=on.count;
        toggles.enabledToggles=on.names;
        toggles.disabledToggleCount=off.count;
        toggles.disabledToggles=off.names;
        if (on.count || off.count) d.nextInChain=&toggles.chain;
        WGPURequestDeviceCallbackInfo dcb=WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
        dcb.mode=WGPUCallbackMode_AllowProcessEvents;
        dcb.userdata1=this;
        dcb.callback=[](WGPURequestDeviceStatus s, WGPUDevice dev, WGPUStringView msg, void *user, void*) {
            DAWNLOG("RequestDevice %d %.*s", s, MSG(msg));
            auto& self=*static_cast<DawnState*>(user);
            self.device=dev; self.created=true;
        };
        wgpuAdapterRequestDevice(adapter,&d,dcb);
        for (int i=0; !created && i<2000; ++i) { wgpuInstanceProcessEvents(instance); usleep(1000); }
        if (!device) return false;
        for (const char *toggle: dawn::native::GetTogglesUsed(device)) DAWNLOG("Toggle %s", toggle);
        queue=wgpuDeviceGetQueue(device);
        return queue!=nullptr;
    }
    void stop() {
        if (queue) wgpuQueueRelease(queue);
        if (device) {wgpuDeviceDestroy(device); wgpuDeviceRelease(device);}
        if (adapter) wgpuAdapterRelease(adapter);
        if (instance) wgpuInstanceRelease(instance);
    }
};
