// SPDX-License-Identifier: GPL-3.0-only
// Derives the Android entry point and lifecycle from openxr/layer-test.
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <android/log.h>
#include <android/hardware_buffer.h>
#include <android/native_activity.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <inttypes.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if PACIFIC_SUBMIT_GUARD
#define XR_USE_TIMESPEC
#include "guard.h"
#endif
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_USE_PLATFORM_ANDROID
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"DirectAHB",__VA_ARGS__)
#define ERR(...) __android_log_print(ANDROID_LOG_ERROR,"DirectAHB",__VA_ARGS__)
#define CHECK(x) do {if (!(x)) {ERR("failed %s line=%d egl=%x gl=%x",#x,__LINE__,eglGetError(),glGetError()); return false;}} while(0)
#define XR(x) do {XrResult r_=(x);if (r_!=XR_SUCCESS) {ERR("failed %s xr=%d",#x,r_);return false;}} while(0)

namespace {
constexpr auto stereo=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr char extension[]="XR_MNDX_android_hardware_buffer";
constexpr char command[]="xrGetSwapchainAHardwareBufferMNDX";
constexpr int width=1280,height=1440;
using GetBuffer=XrResult(XRAPI_PTR *)(XrSwapchain,uint32_t,AHardwareBuffer**);

int64_t now(){
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}

struct Buffer {
    AHardwareBuffer *p=nullptr;
    ~Buffer(){if(p) AHardwareBuffer_release(p);}
};

struct Slot {
    uint64_t id;
    EGLImageKHR egl;
    GLuint texture;
    unsigned uses;
};

#include "vk.h"

struct App {
    Vulkan v;
    bool useVulkan;
    XrInstance instance;
    XrSession session;
    XrSpace local;
    XrSwapchain swap;
    XrGraphicsBindingOpenGLESAndroidKHR binding;
    EGLContext producer;
    EGLSurface surface;
    GLuint readFbo,writeFbo;
    uint32_t count;
    XrSwapchainImageOpenGLESKHR names[8];
    Slot slots[8];
    GetBuffer get;
#if PACIFIC_SUBMIT_GUARD
    PFN_xrConvertTimeToTimespecTimeKHR convert;
#endif
    bool running,quit,inspect;
    unsigned frames,verified,transfers,beginFrame;
    int64_t first,start;
    int seconds;
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client;
    PFNEGLCREATEIMAGEKHRPROC createImage;
    PFNEGLDESTROYIMAGEKHRPROC destroyImage;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC attach;
    PFNEGLCREATESYNCKHRPROC createSync;
    PFNEGLDESTROYSYNCKHRPROC destroySync;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC dupFence;
    PFNEGLWAITSYNCKHRPROC waitSync;

    bool open(ANativeActivity *activity) {
        JNIEnv *env;
        CHECK(activity->vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK);
        auto intent=env->CallObjectMethod(activity->clazz,env->GetMethodID(
            env->GetObjectClass(activity->clazz),"getIntent","()Landroid/content/Intent;"));
        CHECK(intent && !env->ExceptionCheck());
        inspect=env->CallIntMethod(intent,env->GetMethodID(env->GetObjectClass(intent),
            "getIntExtra","(Ljava/lang/String;I)I"),env->NewStringUTF("check"),1);
        CHECK(!env->ExceptionCheck());
        useVulkan=env->CallIntMethod(intent,env->GetMethodID(env->GetObjectClass(intent),
            "getIntExtra","(Ljava/lang/String;I)I"),env->NewStringUTF("vk"),0);
        CHECK(!env->ExceptionCheck());
        seconds=env->CallIntMethod(intent,env->GetMethodID(env->GetObjectClass(intent),
            "getIntExtra","(Ljava/lang/String;I)I"),env->NewStringUTF("seconds"),10);
        CHECK(!env->ExceptionCheck() && (seconds==10 || (!inspect && seconds==120)));
        PFN_xrInitializeLoaderKHR loader;
        XR(xrGetInstanceProcAddr(XR_NULL_HANDLE,"xrInitializeLoaderKHR",
            reinterpret_cast<PFN_xrVoidFunction*>(&loader)));
        XrLoaderInitInfoAndroidKHR li{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM=activity->vm;
        li.applicationContext=activity->clazz;
        XR(loader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&li)));
        XrExtensionProperties properties[256]{};
        for(auto &p:properties)p.type=XR_TYPE_EXTENSION_PROPERTIES;
        uint32_t n=0,version=0;
        XR(xrEnumerateInstanceExtensionProperties(nullptr,256,&n,properties));
        for(uint32_t i=0;i<n;i++)if(!strcmp(properties[i].extensionName,extension))version=properties[i].extensionVersion;
        LOG("enumerated=%u version=%u check=%d",n,version,inspect);
        CHECK(version==1);
        XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        android.applicationVM=activity->vm;
        android.applicationActivity=activity->clazz;
        const char *ext[4]={XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,extension};
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        ci.next=&android;
        strcpy(ci.applicationInfo.applicationName,"DirectAHB");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.enabledExtensionNames=ext;
        ci.enabledExtensionCount=3;
#if PACIFIC_SUBMIT_GUARD
        if(useVulkan && !inspect){
            for(uint32_t i=0;i<n;i++)
                if(!strcmp(properties[i].extensionName,XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME)){
                    ext[ci.enabledExtensionCount++]=XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME;
                    break;
                }
        }
#endif
        XR(xrCreateInstance(&ci,&instance));
#if PACIFIC_SUBMIT_GUARD
        if(ci.enabledExtensionCount==4 &&
           XR_FAILED(xrGetInstanceProcAddr(instance,"xrConvertTimeToTimespecTimeKHR",
                                           reinterpret_cast<PFN_xrVoidFunction*>(&convert))))
            convert=nullptr;
#endif
        XR(xrGetInstanceProcAddr(instance,command,reinterpret_cast<PFN_xrVoidFunction*>(&get)));
        CHECK(get);
        XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
        sys.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId id;
        XR(xrGetSystem(instance,&sys,&id));
        if(!init(instance,id)) return false;
        XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};
        sc.systemId=id;
        sc.next=&binding;
        XR(xrCreateSession(instance,&sc,&session));
        XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
        ref.poseInReferenceSpace.orientation.w=1;
        XR(xrCreateReferenceSpace(session,&ref,&local));
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        info.format=GL_SRGB8_ALPHA8;
        info.width=2*width;info.height=height;
        info.arraySize=info.sampleCount=info.faceCount=info.mipCount=1;
        XR(xrCreateSwapchain(session,&info,&swap));
        for(auto &im:names)im.type=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
        XR(xrEnumerateSwapchainImages(swap,8,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(names)));
        CHECK(count>=2 && count<=8);
        LOG("active=%ux%u slots=%u format=%lld producer=%s",info.width,info.height,count,(long long)info.format,useVulkan?"vulkan":"unshared");
        return true;
    }
    bool events() {
        for (;;) {
            XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
            auto result=xrPollEvent(instance,&ev);
            if (result==XR_EVENT_UNAVAILABLE) return true;
            if (XR_FAILED(result) || ev.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return false;
            if (ev.type!=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
            auto state=reinterpret_cast<XrEventDataSessionStateChanged*>(&ev)->state;
            LOG("state=%d",state);
            if (state==XR_SESSION_STATE_READY && !running) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType=stereo;
                XR(xrBeginSession(session,&begin));
                running=true;
            } else if (state==XR_SESSION_STATE_STOPPING && running) {
                XR(xrEndSession(session));
                running=false;
            } else if (state==XR_SESSION_STATE_EXITING || state==XR_SESSION_STATE_LOSS_PENDING) {
                quit=true;
                return true;
            }
        }
    }
    bool init(XrInstance xr, XrSystemId id) {
        PFN_xrGetOpenGLESGraphicsRequirementsKHR requirements;
        XR(xrGetInstanceProcAddr(xr,"xrGetOpenGLESGraphicsRequirementsKHR",
            reinterpret_cast<PFN_xrVoidFunction*>(&requirements)));
        XrGraphicsRequirementsOpenGLESKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        XR(requirements(xr,id,&limits));
        auto &e=binding;
        e.type=XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR;
        e.display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        const EGLint cfg[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE,0x40,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,
            EGL_ALPHA_SIZE,8,EGL_SAMPLES,0,EGL_NONE};
        const EGLint ctx[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        const EGLint pb[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
        EGLint n;
        if (!eglInitialize(e.display,nullptr,nullptr) || !eglChooseConfig(e.display,cfg,&e.config,1,&n) || !n)
            return false;
        e.context=eglCreateContext(e.display,e.config,nullptr,ctx);
        surface=eglCreatePbufferSurface(e.display,e.config,pb);
        if (!eglMakeCurrent(e.display,surface,surface,e.context)) return false;
        if(useVulkan){
            if(!v.init())return false;
        }else{
            producer=eglCreateContext(e.display,e.config,EGL_NO_CONTEXT,ctx);
            CHECK(producer && producer!=e.context);
        }
#define LOAD(key,name) key=reinterpret_cast<decltype(key)>(eglGetProcAddress(#name));CHECK(key)
        LOAD(client,eglGetNativeClientBufferANDROID);
        LOAD(createImage,eglCreateImageKHR);
        LOAD(destroyImage,eglDestroyImageKHR);
        LOAD(attach,glEGLImageTargetTexture2DOES);
        LOAD(createSync,eglCreateSyncKHR);
        LOAD(destroySync,eglDestroySyncKHR);
        LOAD(dupFence,eglDupNativeFenceFDANDROID);
        LOAD(waitSync,eglWaitSyncKHR);
#undef LOAD
        glGenFramebuffers(1,&readFbo);
        CHECK(glGetError()==GL_NO_ERROR);
        return true;
    }

    bool releaseGL(Fd &fd){
        auto d=binding.display;
        EGLSyncKHR src=createSync(d,EGL_SYNC_NATIVE_FENCE_ANDROID,nullptr);
        CHECK(src);
        glFlush();
        fd.v=dupFence(d,src);
        destroySync(d,src);
        CHECK(fd.v>=0);
        return true;
    }

    bool acquireGL(Fd &fd){
        if(fd.v==-1){++transfers;return true;}
        auto d=binding.display;
        const EGLint attrs[]={EGL_SYNC_NATIVE_FENCE_FD_ANDROID,fd.v,EGL_NONE};
        EGLSyncKHR sync=createSync(d,EGL_SYNC_NATIVE_FENCE_ANDROID,attrs);
        fd.v=-1; // EGL takes ownership of the descriptor.
        CHECK(sync);
        EGLint ok=waitSync(d,sync,0);
        destroySync(d,sync);
        CHECK(ok==EGL_TRUE);
        ++transfers;
        return true;
    }

    bool handoff(EGLContext dst){
        Fd fd;
        CHECK(releaseGL(fd));
        CHECK(eglMakeCurrent(binding.display,surface,surface,dst));
        return acquireGL(fd);
    }

    bool denied(uint32_t i,XrResult expected){
        auto out=reinterpret_cast<AHardwareBuffer*>(uintptr_t(1));
        XrResult r=get(swap,i,&out);
        CHECK(r==expected && !out);
        return true;
    }

    bool bind(GLuint fbo,GLuint texture){
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
        CHECK(glGetError()==GL_NO_ERROR);
        return true;
    }

    bool paint(){
        auto d=binding.display;
        if(!frames)CHECK(denied(0,XR_ERROR_CALL_ORDER_INVALID));
        uint32_t i;
        XR(xrAcquireSwapchainImage(swap,nullptr,&i));
        CHECK(i<count);
        if(!frames)CHECK(denied(i,XR_ERROR_CALL_ORDER_INVALID));
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout=XR_INFINITE_DURATION;
        XR(xrWaitSwapchainImage(swap,&wait));
        if(!frames){
            CHECK(denied((i+1)%count,XR_ERROR_CALL_ORDER_INVALID));
            CHECK(denied(count,XR_ERROR_INDEX_OUT_OF_RANGE));
            CHECK(get(swap,i,nullptr)==XR_ERROR_VALIDATION_FAILURE);
        }
        Buffer b;
        XR(get(swap,i,&b.p));
        CHECK(b.p);
        auto &slot=slots[i];
        uint64_t id;
        CHECK(!AHardwareBuffer_getId(b.p,&id));
        if(slot.uses)CHECK(slot.id==id);
        else {
            AHardwareBuffer_Desc desc{};
            AHardwareBuffer_describe(b.p,&desc);
            LOG("slot=%u id=%" PRIu64 " texture=%u size=%ux%u layers=%u format=%u usage=%#" PRIx64,
                i,id,names[i].image,desc.width,desc.height,desc.layers,desc.format,desc.usage);
            CHECK(desc.width==2*width && desc.height==height && desc.layers==1);
            CHECK(desc.format==AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);
            CHECK((desc.usage&0x300)==0x300);
            for(unsigned j=0;j<count;j++)if(slots[j].uses)CHECK(id!=slots[j].id);
            slot.id=id;
            CHECK(bind(readFbo,names[i].image));
            glClearColor(0,0,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
            glBindFramebuffer(GL_FRAMEBUFFER,0);
        }
        unsigned bit=(frames/12)%2;
        if(useVulkan){
            Fd acquire,release;
            CHECK(releaseGL(acquire));
            CHECK(v.render(i,b.p,bit,acquire,release));
            ++transfers;
            CHECK(acquireGL(release));
        }else{
            CHECK(handoff(producer));
            if(!writeFbo)glGenFramebuffers(1,&writeFbo);
            if(!slot.uses){
                const EGLint attrs[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
                slot.egl=createImage(d,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,client(b.p),attrs);
                CHECK(slot.egl);
                glGenTextures(1,&slot.texture);
                glBindTexture(GL_TEXTURE_2D,slot.texture);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                attach(GL_TEXTURE_2D,slot.egl);
                CHECK(glGetError()==GL_NO_ERROR);
            }
            CHECK(bind(writeFbo,slot.texture));
            glEnable(GL_SCISSOR_TEST);
            for(int eye=0;eye<2;++eye){
                int x=eye*width;
                glScissor(x,0,width,height);
                glClearColor(eye,1,1-eye,1);
                glClear(GL_COLOR_BUFFER_BIT);
                glScissor(x+width/4,height/4,width/2,128);
                glClearColor(bit,eye,1-bit,1);
                glClear(GL_COLOR_BUFFER_BIT);
                for(int stripe=0;stripe<=eye;++stripe){
                    glScissor(x+width/4,1000+stripe*100,width/2,48);
                    glClearColor(0,0,0,1);
                    glClear(GL_COLOR_BUFFER_BIT);
                }
            }
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_FRAMEBUFFER,0);
            CHECK(glGetError()==GL_NO_ERROR);
            CHECK(handoff(binding.context));
        }
        ++slot.uses;
        if(inspect){
            CHECK(bind(readFbo,names[i].image));
            for(int eye=0;eye<2;++eye){
                int x=eye*width;
                for(int k=0;k<3;++k){
                    uint8_t rgb[4]{};
                    glReadPixels(x+width/2,k==0?720:k==1?400:1120,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgb);
                    CHECK(glGetError()==GL_NO_ERROR);
                    int r=k==1?bit:eye,g=k==1?eye:1;
                    int blue=1-r;
                    if(k==2 && eye)r=g=blue=0;
                    if(rgb[0]!=r*255||rgb[1]!=g*255||rgb[2]!=blue*255||rgb[3]!=255){
                        ERR("mismatch frame=%u eye=%d point=%d got=%u,%u,%u,%u",frames,eye,k,rgb[0],rgb[1],rgb[2],rgb[3]);
                        return false;
                    }
                }
            }
            glBindFramebuffer(GL_FRAMEBUFFER,0);
            ++verified;
            if(frames<26||frames%90==0)LOG("aliased frame=%u slot=%u marker=%u left=00ffff right=ffff00",frames,i,bit);
        }
        XR(xrReleaseSwapchainImage(swap,nullptr));
        if(!frames){CHECK(denied(i,XR_ERROR_CALL_ORDER_INVALID));LOG("negative=6 passed");}
        return true;
    }

    bool frame(){
        XrFrameState state{XR_TYPE_FRAME_STATE};
        XR(xrWaitFrame(session,nullptr,&state));
        XR(xrBeginFrame(session,nullptr));
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime=state.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XrCompositionLayerProjectionView out[2]{};
        XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        auto header=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
        if(state.shouldRender){
            XrViewLocateInfo loc{XR_TYPE_VIEW_LOCATE_INFO};
            loc.viewConfigurationType=stereo;
            loc.displayTime=state.predictedDisplayTime;
            loc.space=local;
            XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
            XrViewState vs{XR_TYPE_VIEW_STATE};
            uint32_t n;
            XR(xrLocateViews(session,&loc,&vs,2,&n,views));
            CHECK(n==2 && (vs.viewStateFlags&XR_VIEW_STATE_ORIENTATION_VALID_BIT));
#if PACIFIC_SUBMIT_GUARD
            // The OpenXR epoch is runtime-defined. Never assume a direct cast.
            v.guard.display=0;
            if(start && convert){
                timespec t{};
                if(XR_SUCCEEDED(convert(instance,state.predictedDisplayTime,&t)) &&
                   t.tv_sec>=0 && t.tv_sec<INT64_MAX/1000000000LL && t.tv_nsec>=0 && t.tv_nsec<1000000000LL){
                    v.guard.display=t.tv_sec*1000000000LL+t.tv_nsec;
                    v.guard.period=state.predictedDisplayPeriod;
                }else ++v.guard.errors;
            }
#endif
            CHECK(paint());
            for(int eye=0;eye<2;++eye){
                out[eye].type=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                out[eye].pose=views[eye].pose;
                out[eye].fov=views[eye].fov;
                out[eye].subImage.swapchain=swap;
                out[eye].subImage.imageRect={{eye*width,0},{width,height}};
            }
            layer.space=local;layer.viewCount=2;layer.views=out;
            end.layers=&header;end.layerCount=1;
        }
        XR(xrEndFrame(session,&end));
        if(!state.shouldRender)return true;
#if PACIFIC_SUBMIT_GUARD
        const auto &g=v.guard;
        if(g.resume)LOG("deferred=%ld,%ld,%ld,%ld,%ld,%ld",g.display,g.period,g.before,g.resume,g.after,g.submitted);
#endif
        ++frames;
        auto t=now();
        if(!first)first=t;
        if(!start && t-first>=2000000000LL){start=t;beginFrame=frames;}
        if(start && t-start>=((inspect?5:seconds)*1000000000LL)){
            LOG("window=%lld,%lld intervals=%u fps=%.3f check=%d",(long long)start,(long long)t,
                frames-beginFrame,1e9*(frames-beginFrame)/double(t-start),inspect);
            quit=true;
        }
        return true;
    }

    void close(){
        if(running && XR_SUCCEEDED(xrRequestExitSession(session)))events();
        auto d=binding.display;
        if(d && producer && eglMakeCurrent(d,surface,surface,producer)){
            if(writeFbo)glDeleteFramebuffers(1,&writeFbo);
            for(auto &slot:slots){
                if(slot.texture)glDeleteTextures(1,&slot.texture);
                if(slot.egl)destroyImage(d,slot.egl);
            }
            eglMakeCurrent(d,surface,surface,binding.context);
        }
        if(useVulkan)v.close();
        if(readFbo)glDeleteFramebuffers(1,&readFbo);
        if(swap)xrDestroySwapchain(swap);
        if(local)xrDestroySpace(local);
        if(session)xrDestroySession(session);
        if(d){
            eglMakeCurrent(d,nullptr,nullptr,nullptr);
            if(producer)eglDestroyContext(d,producer);
            if(binding.context)eglDestroyContext(d,binding.context);
            if(surface)eglDestroySurface(d,surface);
            eglTerminate(d);
        }
        if(instance)xrDestroyInstance(instance);
        LOG("closed frames=%u verified=%u fences=%u",frames,verified,transfers);
    }
};
} // namespace
void android_main(android_app *android) {
    App app{};
    android->userData=&app;
    auto activity=android->activity;
    JNIEnv *env;
    if (activity->vm->AttachCurrentThread(&env,nullptr)!=JNI_OK) {
        ANativeActivity_finish(activity);
        return;
    }
    ANativeActivity_setWindowFlags(activity,AWINDOW_FLAG_KEEP_SCREEN_ON,0);
    bool ok=app.open(activity);
    while (ok && !app.quit && !android->destroyRequested) {
        android_poll_source *src;
        int timeout=app.running?0:25;
        while (ALooper_pollOnce(timeout,nullptr,nullptr,reinterpret_cast<void**>(&src))>=0) {
            if (src) src->process(android,src);
            if (android->destroyRequested || app.quit) break;
            timeout=0;
        }
        if (android->destroyRequested || app.quit) break;
        ok=app.events() && (!app.running || app.quit || app.frame());
    }
    if (!ok) ERR("application stopped after failure");
    app.close();
    if (!android->destroyRequested) {
        ANativeActivity_finish(activity);
        while (!android->destroyRequested) {
            android_poll_source *src;
            if (ALooper_pollOnce(-1,nullptr,nullptr,reinterpret_cast<void**>(&src))>=0 && src)
                src->process(android,src);
        }
    }
    activity->vm->DetachCurrentThread();
}
