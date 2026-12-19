#include "prism.h"
#include <android/window.h>
#include <android_native_app_glue.h>
#include <math.h>
#include "quality.h"
#include <stdio.h>
#include <sys/system_properties.h>
#include <string.h>

namespace prism {
int width, height, inner, innerHeight;
static float center;
namespace {
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
struct App {
    XrInstance instance;
    XrSession session;
    XrSpace local;
    XrSwapchain eyes[2];
    bool running, quit;
    unsigned frames;
    XrTime epoch;

    bool open(ANativeActivity *activity) {
        char w[PROP_VALUE_MAX]{}, h[PROP_VALUE_MAX]{}, ffr[PROP_VALUE_MAX]{}, c[PROP_VALUE_MAX]{};
        __system_property_get("debug.go.eye",w);
        __system_property_get("debug.go.eye_height",h);
        __system_property_get("debug.go.ffr",ffr);
        __system_property_get("debug.go.center",c);
        Quality q;
        if (!quality(q,w,h,ffr,c)) {
            ERR("invalid Prism eye, eye_height, ffr or center setting");
            return false;
        }
        width=q.width; height=q.height;
        inner=q.inner; innerHeight=q.innerHeight; center=q.center;
        LOG("lighting=dual ssgi=6 volume=analytic");
        LOG("render=%dx%dx2 resolve=%d FFR=%d", inner,innerHeight,width,inner!=width);
        LOG("eye=%dx%d source=%dx%d center=%.3f",width,height,inner,innerHeight,center*inner/width);
        PFN_xrInitializeLoaderKHR loader;
        XR(xrGetInstanceProcAddr(XR_NULL_HANDLE,"xrInitializeLoaderKHR",
            reinterpret_cast<PFN_xrVoidFunction*>(&loader)));
        XrLoaderInitInfoAndroidKHR li{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM=activity->vm;
        li.applicationContext=activity->clazz;
        XR(loader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&li)));
        XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        android.applicationVM=activity->vm;
        android.applicationActivity=activity->clazz;
        const char *ext[] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
#ifdef PRISM_VK
            XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME
#else
            XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME
#endif
        };
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        ci.next=&android;
        strcpy(ci.applicationInfo.applicationName,"Prism");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.enabledExtensionNames=ext;
        ci.enabledExtensionCount=2;
        XR(xrCreateInstance(&ci,&instance));
        XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
        sys.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId id;
        XR(xrGetSystem(instance,&sys,&id));
        if (!init(instance,id)) return false;
        XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};
        sc.systemId=id;
        sc.next=binding();
        XR(xrCreateSession(instance,&sc,&session));
        XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
        ref.poseInReferenceSpace.orientation.w=1;
        XR(xrCreateReferenceSpace(session,&ref,&local));
        XrSwapchainCreateInfo swap{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        swap.usageFlags=XR_SWAPCHAIN_USAGE_SAMPLED_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
#ifdef PRISM_VK
        swap.format=VK_FORMAT_R8G8B8A8_UNORM;
#else
        swap.format=0x8058; // GL_RGBA8
#endif
        swap.width=width; swap.height=height;
        swap.sampleCount=swap.faceCount=swap.arraySize=swap.mipCount=1;
        for (auto &eye:eyes) XR(xrCreateSwapchain(session,&swap,&eye));
        return images(eyes);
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

    bool render(XrTime time, XrView views[2], XrCompositionLayerProjectionView out[2]) {
        if (!epoch) epoch=time;
        float t=float((time-epoch)*1e-9);
        Frame f{};
        f.anim[0]=cosf(.66f*t); f.anim[1]=sinf(.66f*t);
        f.anim[2]=cosf(.95f*t); f.anim[3]=sinf(.95f*t);
        f.opts[0]=float(inner)/width; f.opts[1]=float(innerHeight)/height; f.opts[2]=center;
        uint32_t indices[2];
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout=XR_INFINITE_DURATION;
        for (int i=0;i<2;++i) {
            auto &v=views[i];
            auto &p=v.pose.position;
            auto &q=v.pose.orientation;
            f.eye[i][0]=p.x; f.eye[i][1]=p.y; f.eye[i][2]=p.z;
            f.rot[i][0]=q.x; f.rot[i][1]=q.y; f.rot[i][2]=q.z; f.rot[i][3]=q.w;
            f.tan[i][0]=tanf(v.fov.angleLeft); f.tan[i][1]=tanf(v.fov.angleRight);
            f.tan[i][2]=tanf(v.fov.angleDown); f.tan[i][3]=tanf(v.fov.angleUp);
            out[i].type=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            out[i].pose=v.pose;
            out[i].fov=v.fov;
            out[i].subImage.swapchain=eyes[i];
            out[i].subImage.imageRect.extent={width,height};
            XR(xrAcquireSwapchainImage(eyes[i],nullptr,&indices[i]));
            XR(xrWaitSwapchainImage(eyes[i],&wait));
            if (indices[i]>=count) return false;
        }
        if (!draw(f,indices)) return false;
        for (auto eye:eyes) XR(xrReleaseSwapchainImage(eye,nullptr));
        return true;
    }

    bool frame() {
        XrFrameState state{XR_TYPE_FRAME_STATE};
        XR(xrWaitFrame(session,nullptr,&state));
        XR(xrBeginFrame(session,nullptr));
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime=state.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerProjectionView out[2]{};
        auto base=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
        if (state.shouldRender) {
            XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
            locate.viewConfigurationType=stereo;
            locate.displayTime=end.displayTime;
            locate.space=local;
            XrViewState flags{XR_TYPE_VIEW_STATE};
            XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
            uint32_t n=0;
            XR(xrLocateViews(session,&locate,&flags,2,&n,views));
            if (n==2 && (flags.viewStateFlags&XR_VIEW_STATE_ORIENTATION_VALID_BIT)) {
                if (!render(end.displayTime,views,out)) return false;
                layer.space=local;
                layer.viewCount=2;
                layer.views=out;
                end.layers=&base;
                end.layerCount=1;
            }
        }
        XR(xrEndFrame(session,&end));
        if (end.layerCount && ++frames%360==1) {
            LOG("stereo=%u x=%.4f,%.4f",frames,out[0].pose.position.x,out[1].pose.position.x);
        }
        return true;
    }

    void close() {
        if (running && XR_SUCCEEDED(xrRequestExitSession(session))) events();
        shutdownImages();
        for (auto eye:eyes) if (eye) xrDestroySwapchain(eye);
        if (local) xrDestroySpace(local);
        if (session) xrDestroySession(session);
        shutdown();
        if (instance) xrDestroyInstance(instance);
        LOG("closed frames=%u",frames);
    }
};

int32_t input(android_app *app,AInputEvent *event) {
    if (AInputEvent_getType(event)!=AINPUT_EVENT_TYPE_KEY) return 0;
    auto key=AKeyEvent_getKeyCode(event);
    if (key!=AKEYCODE_BACK && key!=AKEYCODE_BUTTON_MODE && key!=AKEYCODE_ESCAPE) return 0;
    if (AKeyEvent_getAction(event)==AKEY_EVENT_ACTION_UP) static_cast<App*>(app->userData)->quit=true;
    return 1;
}
} // namespace
} // namespace prism

void android_main(android_app *android) {
    prism::App app{};
    android->userData=&app;
    android->onInputEvent=prism::input;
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
