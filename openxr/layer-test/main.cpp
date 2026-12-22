#include <android/log.h>
#include <jni.h>
#include <stdint.h>
#ifdef LAYERS_VK
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#else
#include <EGL/egl.h>
#define XR_USE_GRAPHICS_API_OPENGL_ES
#endif
#define XR_USE_PLATFORM_ANDROID
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "LayerCheck", __VA_ARGS__)
#define ERR(...) __android_log_print(ANDROID_LOG_ERROR, "LayerCheck", __VA_ARGS__)
#define XR(expr) do { const XrResult r_ = (expr); if (XR_FAILED(r_)) { \
    ERR("%s failed %d", #expr, r_); return false; } } while (0)

#include <GLES3/gl3.h>
#include <stdlib.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <math.h>
#include <sys/system_properties.h>
#include <string.h>

namespace layers {

namespace {
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
struct App {
#ifdef LAYERS_ARRAY
    static constexpr unsigned slices=2;
#else
    static constexpr unsigned slices=1;
#endif
#ifdef LAYERS_FACES
    // +X, -X, +Y, -Y, +Z, -Z. Opposite faces are complementary.
    static constexpr float faceColors[6][3] = {
        {1,0,0}, {0,1,1}, {0,1,0}, {1,0,1}, {1,1,0}, {0,0,1}};
#endif
    static bool cube(int index) {
#ifdef LAYERS_SKY
        return index==0;
#else
        (void)index;
        return false;
#endif
    }
    XrInstance instance;
    XrSession session;
    XrSpace local;
    XrSwapchain images[3];
#ifdef LAYERS_VK
#include "vulkan.h"
#else
    XrGraphicsBindingOpenGLESAndroidKHR binding;
    EGLSurface surface;
    GLuint fbo;
#endif
    uint32_t layerCount;
    bool running, quit;
    unsigned frames;

    bool open(ANativeActivity *activity) {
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
#ifdef LAYERS_CURVED
#ifdef LAYERS_SKY
            XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME,
#endif
            XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,
            XR_KHR_COMPOSITION_LAYER_EQUIRECT2_EXTENSION_NAME,
#endif
#ifdef LAYERS_VK
            XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME
#else
            XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME
#endif
        };
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        ci.next=&android;
        strcpy(ci.applicationInfo.applicationName,"LayerCheck");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.enabledExtensionNames=ext;
        ci.enabledExtensionCount=sizeof(ext)/sizeof(ext[0]);
        XR(xrCreateInstance(&ci,&instance));
        XrSystemGetInfo sys{XR_TYPE_SYSTEM_GET_INFO};
        sys.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId id;
        XR(xrGetSystem(instance,&sys,&id));
        XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
        XR(xrGetSystemProperties(instance,id,&props));
        char value[PROP_VALUE_MAX]{};
        __system_property_get("debug.go.layers",value);
        // The rejection test is valid only for runtimes with a 16-layer limit.
        const bool probeLimit=slices==2 && props.graphicsProperties.maxLayerCount==16;
        layerCount=value[0] ? strtoul(value,nullptr,10) : (probeLimit?17:16);
        if (layerCount==17 && props.graphicsProperties.maxLayerCount>=17) layerCount=16;
        if (!layerCount || layerCount>17) layerCount=16;
#ifdef LAYERS_FACES
        layerCount=2;
#endif
        LOG("reported=%u requested=%u",props.graphicsProperties.maxLayerCount,layerCount);
        if (!init(instance,id)) return false;
        XrSessionCreateInfo sc{XR_TYPE_SESSION_CREATE_INFO};
        sc.systemId=id;
        sc.next=&binding;
        XR(xrCreateSession(instance,&sc,&session));
        XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
        ref.poseInReferenceSpace.orientation.w=1;
        XR(xrCreateReferenceSpace(session,&ref,&local));
        XrSwapchainCreateInfo swap{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        swap.usageFlags=XR_SWAPCHAIN_USAGE_SAMPLED_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
#ifdef LAYERS_VK
        swap.format=VK_FORMAT_R8G8B8A8_UNORM;
#else
        swap.format=GL_RGBA8;
#endif
        swap.width=swap.height=256;
        swap.sampleCount=swap.faceCount=swap.mipCount=1;
        swap.arraySize=slices;
        if(slices==2)swap.createFlags=XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
#ifndef LAYERS_VK
        glGenFramebuffers(1,&fbo);
#endif
        for (int i=0;i<3;++i) {
#ifdef LAYERS_FACES
            if(i!=0)break;
#endif
            swap.arraySize=cube(i)?1:slices;
            swap.faceCount=cube(i)?6:1;
            XR(xrCreateSwapchain(session,&swap,&images[i]));
            if (!paint(i)) return false;
        }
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

#ifndef LAYERS_VK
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
        return true;
    }

    void shutdown() {
        auto &e=binding;
        if (e.display) {
            eglMakeCurrent(e.display,nullptr,nullptr,nullptr);
            if (e.context) eglDestroyContext(e.display,e.context);
            if (surface) eglDestroySurface(e.display,surface);
            eglTerminate(e.display);
        }
    }

    // One release per swapchain, reused for every frame. Each atlas tile
    // has a white cap on its upper edge for a visible orientation check.
    bool paint(int i) {
        XrSwapchainImageOpenGLESKHR textures[3]{};
        for (auto &t:textures) t.type=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
        uint32_t n,index;
        XR(xrEnumerateSwapchainImages(images[i],3,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(textures)));
        XR(xrAcquireSwapchainImage(images[i],nullptr,&index));
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout=XR_INFINITE_DURATION;
        XR(xrWaitSwapchainImage(images[i],&wait));
        if (index>=n || n>3) return false;
        if(slices==2 && n!=1)return false;
        for(unsigned slice=0;slice<(cube(i)?6:slices);++slice) {
            if(!paintSlice(i,textures[index].image,slice))return false;
        }
        XR(xrReleaseSwapchainImage(images[i],nullptr));
        return true;
    }

    bool paintSlice(int i,GLuint image,unsigned slice) {
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        if(cube(i))glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_CUBE_MAP_POSITIVE_X+slice,image,0);
        else if(slices>1)glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,image,0,slice);
        else glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,image,0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
        if (i==0) glClearColor(.055f,.10f,.18f,1.f);
#ifdef LAYERS_FACES
        if (cube(i)) {
            auto &c=faceColors[slice];
            glClearColor(c[0],c[1],c[2],.25f);
        }
#else
        if (cube(i) && slice!=5)glClearColor(0,1,0,1);
#endif
        if (i==1) glClearColor(0,0,0,.55f);
        if (i<2) glClear(GL_COLOR_BUFFER_BIT);
        else {
            constexpr float palette[][3]={{1,.4f,.1f},{.1f,.8f,1},{.85f,.35f,.75f},{1,.95f,.3f}};
            glClearColor(0,1,0,1);
            glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            for (int k=0;k<8;++k) {
                if(unsigned(k)%slices!=slice)continue;
                const auto &rgb=palette[k/2];
                auto x=k%2*128, y=k/2*64;
                glScissor(x,y,128,64);
                const float a=.72f, mul=k%2 ? 1.f : a;
                glClearColor(rgb[0]*mul,rgb[1]*mul,rgb[2]*mul,a);
                glClear(GL_COLOR_BUFFER_BIT);
                glScissor(x,y+56,128,8);
                glClearColor(1,1,1,1);
                glClear(GL_COLOR_BUFFER_BIT);
            }
            glDisable(GL_SCISSOR_TEST);
        }
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        if (glGetError()!=GL_NO_ERROR) return false;
        return true;
    }

#endif
    bool frame() {
        XrFrameState state{XR_TYPE_FRAME_STATE};
        XR(xrWaitFrame(session,nullptr,&state));
        XR(xrBeginFrame(session,nullptr));
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime=state.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XrCompositionLayerProjection projections[2]{};
        XrCompositionLayerProjectionView out[2][2]{};
        XrCompositionLayerQuad quads[14]{};
#ifdef LAYERS_CURVED
#ifdef LAYERS_SKY
        XrCompositionLayerCubeKHR sky{XR_TYPE_COMPOSITION_LAYER_CUBE_KHR};
#ifdef LAYERS_FACES
        XrCompositionLayerCubeKHR opposite{XR_TYPE_COMPOSITION_LAYER_CUBE_KHR};
#endif
#endif
        XrCompositionLayerCylinderKHR cylinder{XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
        XrCompositionLayerEquirect2KHR sphere{XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR};
#endif
        const XrCompositionLayerBaseHeader *layers[17]{};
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
                // Background, 6 quads, 55% black overlay, 6 more quads, two eye markers.
                for (int i=0;i<2;++i) {
                    auto &p=projections[i];
                    p.type=XR_TYPE_COMPOSITION_LAYER_PROJECTION;
                    p.space=local;
                    if (i) p.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                    p.viewCount=2;
                    p.views=out[i];
                    for (int eye=0;eye<2;++eye) {
                        auto &v=out[i][eye];
                        v.type=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                        v.pose=views[eye].pose;
                        v.fov=views[eye].fov;
                        v.subImage={images[i],{{0,0},{256,256}},unsigned(eye)%slices};
                    }
                    layers[i*7]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&p);
                }
                for (int i=0;i<14;++i) {
                    auto &q=quads[i];
                    int col=(i%2)+(i>=6?2:0), row=i%6/2;
                    q.type=XR_TYPE_COMPOSITION_LAYER_QUAD;
                    q.space=local;
                    q.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
                    q.pose.orientation.w=1;
                    q.pose.position={(col-1.5f)*.37f,(1-row)*.32f,-1.45f};
                    q.size={.33f,.27f};
                    if (i>=12) {
                        q.eyeVisibility=i==12 ? XR_EYE_VISIBILITY_LEFT : XR_EYE_VISIBILITY_RIGHT;
                        q.pose.position={(i==12?-.16f:.16f),.64f,-1.45f};
                        q.size={.22f,.1f};
                        row=3;
                    }
                    q.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                    if (i%2) q.layerFlags|=XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
                    q.subImage={images[2],{{128*(i%2)+1,64*row+1},{126,62}},unsigned(i)%slices};
                    layers[i<6?i+1:i+2]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);
                }
#ifdef LAYERS_CURVED
#ifdef LAYERS_SKY
                // Keep the verifier's palette, tile centers and asymmetric
                // cap probes. Only the cube's -Z face has the correct color.
                sky.space=local;
                sky.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
                sky.orientation.w=1;
                sky.swapchain=images[0];
                layers[0]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&sky);
#endif
                cylinder.space=local;
                cylinder.layerFlags=quads[8].layerFlags;
                cylinder.subImage=quads[8].subImage;
                cylinder.pose=quads[8].pose;
                cylinder.pose.position.z=0;
                cylinder.radius=1.45f;
                cylinder.centralAngle=2*atanf(.165f/cylinder.radius);
                cylinder.aspectRatio=cylinder.radius*cylinder.centralAngle/.27f;
                layers[10]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&cylinder);
                sphere.space=local;
                sphere.layerFlags=quads[9].layerFlags;
                sphere.subImage=quads[9].subImage;
                sphere.pose=quads[9].pose;
                sphere.pose.position.z=0;
                sphere.radius=cylinder.radius;
                sphere.centralHorizontalAngle=cylinder.centralAngle;
                sphere.upperVerticalAngle=atanf(.135f/sphere.radius);
                sphere.lowerVerticalAngle=-sphere.upperVerticalAngle;
                layers[11]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&sphere);
#endif
#ifdef LAYERS_FACES
                // Look toward opposite corners of the same cube at once.
                // The second layer contributes one quarter of the linear
                // color. Both eyes must resolve all six source faces.
                sky.orientation={-.32505758f,.32505758f,0,.88807383f};
                opposite=sky;
                opposite.orientation={.62796303f,-.62796303f,0,.45970084f};
                opposite.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
                    XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
                layers[1]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&opposite);
#endif
                layers[16]=layers[0];
                end.layers=layers;
                end.layerCount=layerCount;
            }
        }
        if (end.layerCount==17) {
            XrResult r=xrEndFrame(session,&end);
            LOG("17 layers rejected=%d result=%d",r==XR_ERROR_LAYER_LIMIT_EXCEEDED,r);
            if (r!=XR_ERROR_LAYER_LIMIT_EXCEEDED) return false;
            end.layerCount=layerCount=16;
        }
        XR(xrEndFrame(session,&end));
        if (end.layerCount && ++frames%360==1) LOG("submitted=%u frames=%u",layerCount,frames);
        return true;
    }

    void close() {
        if (running && XR_SUCCEEDED(xrRequestExitSession(session))) events();
#ifndef LAYERS_VK
        if (fbo) glDeleteFramebuffers(1,&fbo);
#endif
        for (int i=2;i>=0;--i) if (images[i]) xrDestroySwapchain(images[i]);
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
} // namespace layers

void android_main(android_app *android) {
    layers::App app{};
    android->userData=&app;
    android->onInputEvent=layers::input;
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
