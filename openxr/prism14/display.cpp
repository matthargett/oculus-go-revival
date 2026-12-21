// SPDX-License-Identifier: GPL-3.0-only
// Pacific Android 14 bring-up. One opaque stereo projection layer.
// Orientation tracking is opt-in and requires fresh calibrated BMI055 data.
#include "vk.h"
#include "layers.h"
#if PACIFIC_DIRECT_GL
#include "direct-gl.h"
#endif
#include <string.h>
#include <stdlib.h>
#include "capture-gl.h"
#ifdef PACIFIC_IMU
#include "pose-client.h"
#endif

#ifdef PACIFIC_WARP
#include "warp-thread.h"
#endif
namespace {
HxSessionGfx *session;
JavaVM *vm;
jobject activity;
jmethodID exposed,focus,surface,valid;

bool vkMode;
JNIEnv *env() {
    JNIEnv *e=nullptr;
    return vm && vm->GetEnv((void**)&e,JNI_VERSION_1_6)==JNI_OK ? e:nullptr;
}
bool error(JNIEnv *e) {
    if(!e->ExceptionCheck()) return false;
    e->ExceptionClear();
    return true;
}
#include "activity-surface.h"
ANativeWindow *current() {
    JNIEnv *e=env();
    if(!e || !activity) return nullptr;
    jobject s=nullptr;
    if(exposed) s=e->CallObjectMethod(activity,exposed);
    else if(child) s=e->CallObjectMethod(child,surface);
    if(error(e) || !s) return nullptr;
    auto ok=e->CallBooleanMethod(s,valid);
    ANativeWindow *w=(!error(e) && ok)?ANativeWindow_fromSurface(e,s):nullptr;
    e->DeleteLocalRef(s);
    if(error(e)) { if(w) ANativeWindow_release(w); return nullptr; }
    return w;
}
void disconnect(HxSessionGfx *s) {
#ifdef PACIFIC_WARP
    warp::stop();
#endif
#ifdef GFX_VK
    if(s->vulkan) wsi::detach();
#endif
    if(s->surface) eglDestroySurface(s->display,s->surface);
    if(s->window) ANativeWindow_release(s->window);
    s->surface=EGL_NO_SURFACE; s->window=nullptr;
}
float refresh() {
    JNIEnv *e=env();
    if(!e || !activity) return 0;
    jclass a=e->GetObjectClass(activity);
    auto get=e->GetMethodID(a,"getDisplay","()Landroid/view/Display;");
    e->DeleteLocalRef(a);
    if(error(e) || !get) return 0;
    jobject d=e->CallObjectMethod(activity,get);
    if(error(e) || !d) return 0;
    auto c=e->GetObjectClass(d);
    auto rate=e->GetMethodID(c,"getRefreshRate","()F");
    float hz=(!error(e) && rate)?e->CallFloatMethod(d,rate):0;
    if(error(e)) hz=0;
    // Android may report a per-UID render rate to the activity. The
    // compositor follows the active physical mode, not that divisor.
    auto mode=e->GetMethodID(c,"getMode","()Landroid/view/Display$Mode;");
    if(!error(e) && mode) {
        auto m=e->CallObjectMethod(d,mode);
        if(!error(e) && m) {
            auto cls=e->GetObjectClass(m);
            auto physical=e->GetMethodID(cls,"getRefreshRate","()F");
            if(!error(e) && physical) {
                float scan=e->CallFloatMethod(m,physical);
                if(!error(e) && scan>29 && scan<150) {
                    LOG("XR_DISPLAY app=%.3f mode=%.3f",hz,scan);
                    hz=scan;
                }
            }
            e->DeleteLocalRef(cls);
            e->DeleteLocalRef(m);
        }
    }
    e->DeleteLocalRef(c); e->DeleteLocalRef(d);
    return hz;
}

bool setupGL(HxSessionGfx *s) {
    const char *source[]={
        "#version 300 es\nout highp vec2 v; void main(){vec2 q=vec2((gl_VertexID<<1)&2,gl_VertexID&2); v=q; gl_Position=vec4(2.*q-1.,0,1);}",
        "#version 300 es\nprecision highp float; in vec2 v; out vec4 color;"
        "uniform highp sampler2D tex; uniform vec4 uv; uniform int turn;"
        "void main(){vec2 p=turn!=0?vec2(1.-v.y,v.x):v; color=texture(tex,uv.xy+p*uv.zw);}"};
    s->program=glCreateProgram();
    for(int i=0;i<2;++i) {
        GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
        glShaderSource(sh,1,&source[i],nullptr);
        glCompileShader(sh); glAttachShader(s->program,sh); glDeleteShader(sh);
    }
    glLinkProgram(s->program);
    GLint linked=0;
    glGetProgramiv(s->program,GL_LINK_STATUS,&linked);
    if(!linked) {
        char m[512]={};
        glGetProgramInfoLog(s->program,sizeof(m),nullptr,m);
        ERR("GL program %s",m);
        return false;
    }
    s->tex=glGetUniformLocation(s->program,"tex");
    s->uv=glGetUniformLocation(s->program,"uv");
    s->turn=glGetUniformLocation(s->program,"turn");
    return glGetError()==GL_NO_ERROR;
}

bool presentGL(HxSessionGfx *s,const HxComposeView *views) {
    if(eglGetCurrentContext()!=s->context) { ERR("application EGL context changed");return false; }
    if(!s->surface) {
        s->surface=eglCreateWindowSurface(s->display,s->config,s->window,nullptr);
        if(!s->surface) { ERR("eglCreateWindowSurface %#x",eglGetError());return false; }
    }
    EGLSurface draw=eglGetCurrentSurface(EGL_DRAW), read=eglGetCurrentSurface(EGL_READ);
    if(!eglMakeCurrent(s->display,s->surface,s->surface,s->context)) {
        ERR("eglMakeCurrent %#x",eglGetError());return false;
    }
    int w=0,h=0;
    eglQuerySurface(s->display,s->surface,EGL_WIDTH,&w);
    eglQuerySurface(s->display,s->surface,EGL_HEIGHT,&h);
    if(!s->frames) LOG("GL window %dx%d, rotation=%d",w,h,w<h?90:0);
    // Preserve the application's current GL bindings, including Dawn's cache.
    GLint fbo=0,program=0,viewport[4]{},unit=0,tex=0,sampler=0,vao=0;
    GLboolean mask[4]{};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);
    glGetIntegerv(GL_CURRENT_PROGRAM,&program); glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
    glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&unit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex); glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    GLenum tests[]={GL_SCISSOR_TEST,GL_BLEND,GL_DEPTH_TEST,GL_CULL_FACE,GL_STENCIL_TEST,GL_RASTERIZER_DISCARD,GL_DITHER};
    bool on[7];
    for(int i=0;i<7;i++) { on[i]=glIsEnabled(tests[i]); glDisable(tests[i]); }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);glBindVertexArray(0);
    glColorMask(1,1,1,1);glBindSampler(0,0);glUseProgram(s->program);
    glUniform1i(s->tex,0); glUniform1i(s->turn,w<h);
    for(int e=0;e<2;++e) {
        auto &v=views[e];
        HxSwapchainGfx *sc=v.swapchain;
        auto &r=v.rect;
        glUniform4f(s->uv,float(r.offset.x)/sc->width,float(r.offset.y)/sc->height,
                    float(r.extent.width)/sc->width,float(r.extent.height)/sc->height);
        glBindTexture(GL_TEXTURE_2D,sc->textures[v.imageIndex]);
        if(w<h) glViewport(0,e?0:h/2,w,e?h/2:h-h/2);
        else glViewport(e?w/2:0,0,e?w-w/2:w/2,h);
        glDrawArrays(GL_TRIANGLES,0,3);
    }
    glUseProgram(program);glBindVertexArray(vao);
    glBindTexture(GL_TEXTURE_2D,tex);glBindSampler(0,sampler);glActiveTexture(unit);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glColorMask(mask[0],mask[1],mask[2],mask[3]);
    for(int i=0;i<7;i++) if(on[i]) glEnable(tests[i]);
    auto glError=glGetError();
    if(!glError && !s->frames) audit::capture(views,w,h);
    bool ok=w>0 && h>0 && !glError && eglSwapBuffers(s->display,s->surface);
    if(!ok) ERR("GLES present failed gl=%#x egl=%#x",glError,eglGetError());
    return eglMakeCurrent(s->display,draw,read,s->context) && ok;
}
} // namespace

namespace go_vk {
VkInstance instance;
VkPhysicalDevice physical;
PFN_vkGetInstanceProcAddr get;
bool select(bool vulkan) {
    vkMode=vulkan;
    instance=nullptr;physical=nullptr;
#ifdef GFX_VK
    get=vkGetInstanceProcAddr;
    return true;
#else
    return !vulkan;
#endif
}
bool extensions(bool device,char (&names)[4096]) {
    strcpy(names,device?"VK_KHR_swapchain":"VK_KHR_surface VK_KHR_android_surface");
    return vkMode;
}
}

bool pacificActivity(JavaVM *jvm,jobject obj) {
    vm=jvm;
    JNIEnv *e=env();
    if(!e || !obj || activity) return false;
    jclass a=e->GetObjectClass(obj);
#ifdef PACIFIC_WARP
    warp::fadeOnLoss=false;
    auto getIntent=e->GetMethodID(a,"getIntent","()Landroid/content/Intent;");
    if(!error(e) && getIntent) {
        jobject intent=e->CallObjectMethod(obj,getIntent);
        if(!error(e) && intent) {
            jclass cls=e->GetObjectClass(intent);
            auto extra=e->GetMethodID(cls,"getBooleanExtra","(Ljava/lang/String;Z)Z");
            if(!error(e) && extra) {
                jstring name=e->NewStringUTF("org.gorevival.xr14.FADE_ON_LOSS");
                auto fade=e->CallBooleanMethod(intent,extra,name,JNI_FALSE);
                if(!error(e))warp::fadeOnLoss=fade;
                e->DeleteLocalRef(name);
            }
            e->DeleteLocalRef(cls);e->DeleteLocalRef(intent);
        }
    }
    LOG("XR_TRAVEL 3DoF loss=%s",warp::fadeOnLoss?"fade":"hold");
#endif
    focus=e->GetMethodID(a,"hasWindowFocus","()Z");
    if(error(e)||!focus) return false;
    exposed=e->GetMethodID(a,"goXrSurface","()Landroid/view/Surface;");
    if(error(e)) exposed=nullptr;
    if(!exposed && !loadChild(e,obj)) {
        ERR("Unable to initialize runtime-owned Activity surface");
        e->DeleteLocalRef(a);
        return false;
    }
    e->DeleteLocalRef(a);
    a=e->FindClass("android/view/Surface");
    valid=e->GetMethodID(a,"isValid","()Z"); e->DeleteLocalRef(a);
    if(error(e)||!valid) return false;
    activity=e->NewGlobalRef(obj);
    LOG("NativeActivity surface path=%s",exposed?"public bridge":"runtime child");
    return activity!=nullptr;
}

#if PACIFIC_KEY_TEST
static jmethodID keyPoll;
bool pacificEnableKeyTest() {
    auto *e=env();
    keyPoll=nullptr;
    if(!e || !child)return false;
    auto cls=e->GetObjectClass(child);
    if(error(e) || !cls)return false;
    auto enable=e->GetMethodID(cls,"enableKeyTest","()V");
    if(!error(e) && enable) {
        auto poll=e->GetMethodID(cls,"pollSelect","()Z");
        if(!error(e) && poll) {
            e->CallVoidMethod(child,enable);
            if(!error(e))keyPoll=poll;
        }
    }
    e->DeleteLocalRef(cls);
    if(keyPoll)LOG("XR_KEY_TEST profile=right-simple pose=none");
    return keyPoll!=nullptr;
}
#endif

bool pacificHasFocus() {
    JNIEnv *e=env();
    if(!e || !activity) return false;
    bool f=e->CallBooleanMethod(activity,focus);
    return !error(e) && f;
}
bool pacificTravel() { return true; }
bool pacificSyncSurface() {
    if(!session) return false;
    auto w=current();
    if(w==session->window) {
        if(w) ANativeWindow_release(w);
        return w;
    }
    disconnect(session);
    if(!w) return false;
    session->window=w;
    LOG("Surface attached %dx%d",ANativeWindow_getWidth(w),ANativeWindow_getHeight(w));
    return true;
}
bool pacificSubmitFailed() { return session && session->failed; }
bool pacificTransfer(HxSwapchainGfx *sc,uint32_t i,bool acquire) {
    if(!session || !sc || i>=EyeBuffers) return false;
#ifdef GFX_VK
#ifdef PACIFIC_WARP
    return warp::transfer(sc,i,acquire,session->vulkan);
#endif
    if(session->vulkan && acquire) return wsi::acquire(sc,i);
#endif
    return true;
}
#if PACIFIC_ORDERED
void pacificComposeLayers(HxSessionGfx *g,const HxConfig& cfg,const XrPosef& head,const PacificLayers& batch) {
    g->failed=false;
    if(!batch.count || !g->window) { warp::stop(); return; }
    if(batch.count>ovrMaxLayerCount) { g->failed=true;return; }
#if PACIFIC_DIRECT_GL
    if(!g->vulkan && pacific::directPair(batch)) {
        const auto &views=batch.items[0].views;
        g->failed=!warp::publish(g,views,cfg.refreshHz);
        if(!g->failed && ++g->frames<=2)
            LOG("XR_DIRECT_GL left=%dx%d right=%dx%d flip=%d,%d alpha=%s",
                views[0].rect.extent.width,views[0].rect.extent.height,
                views[1].rect.extent.width,views[1].rect.extent.height,
                views[0].fov.angleUp<0,views[1].fov.angleUp<0,
                !views[0].blendAlpha?"opaque":views[0].premultiplied?"premultiplied":"straight");
        return;
    }
#endif
    HxComposeView v[2]{};
    const auto &first=batch.items[0];
    for (int e=0;e<2;++e) {
        v[e].swapchain=first.quad?first.plane.swapchain:first.views[e].swapchain;
        v[e].imageIndex=first.quad?first.plane.imageIndex:first.views[e].imageIndex;
        v[e].pose=hx::compose(head,{{0,0,0,1},{(e?0.5f:-0.5f)*cfg.ipdM,0,0}});
        v[e].rect.extent={1280,1440};
    }
    g->failed=!warp::publish(g,v,cfg.refreshHz,&batch);
    if(!g->failed && ++g->frames<=2)
        LOG("XR_ORDERED count=%u eyes=1280x1440",batch.count);
}
#else
void pacificComposeLayers(HxSessionGfx *g,const HxConfig&,const XrPosef&,const PacificLayers&) {
    g->failed=true; // The adapter rejects non-projection layers.
}

#endif
namespace hxp {
int64_t nowNs() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return int64_t(t.tv_sec)*1000000000+t.tv_nsec;
}
void init(void*,void*) {}
void trackerStart() {}
void trackerStop() {
#ifdef PACIFIC_IMU
    motion::stop();
#endif
    JNIEnv *e=env();
#if PACIFIC_KEY_TEST
    keyPoll=nullptr;
#endif
    releaseChild(e);
    if(e && activity) e->DeleteGlobalRef(activity);
    activity=nullptr; vm=nullptr;
}
void recenter() {}
void readInput(HxInput *i) {
    *i={};
#if PACIFIC_KEY_TEST
    auto *e=env();
    if(e && child && keyPoll) {
        auto select=e->CallBooleanMethod(child,keyPoll);
        if(!error(e))i->touch=select;
    }
#endif
}
bool readHands(HxHandShared*,bool) { return false; }
void haptic(int,float,int64_t) {}
void passthroughWanted() {}
bool headPose(int64_t when,const HxConfig&,XrPosef *pose) {
    *pose=hx::identity();
#ifdef PACIFIC_IMU
    motion::sample(when,&pose->orientation);
#else
    (void)when;
#endif
    return true;
}
void loadConfig(HxConfig *c) {
    *c={}; c->ipdM=.0635f;c->fovDeg=90.f;
    c->eyeWidthPx=1280;c->eyeHeightPx=1440;
    float hz=refresh();
    c->refreshHz=(hz>29 && hz<150)?hz:60.f;
#ifdef PACIFIC_IMU
    LOG("BMI055 optional orientation test, IPD=63.5mm display=%.3f Hz pacing=%.3f Hz",hz,c->refreshHz);
#else
    LOG("Fixed seated test, tracking=none IPD=63.5mm display=%.3f Hz pacing=%.3f Hz",hz,c->refreshHz);
#endif
}
XrResult gfxCreateSession(const void *binding,HxSessionGfx **out) {
    if(!binding || session) return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    auto *s=static_cast<HxSessionGfx*>(calloc(1,sizeof(HxSessionGfx)));
    if(!s) return XR_ERROR_OUT_OF_MEMORY;
    s->vulkan=vkMode;
    bool ok=false;
    if(!s->vulkan) {
        const auto *b=static_cast<const XrGraphicsBindingOpenGLESAndroidKHR*>(binding);
        s->display=b->display;s->context=b->context;s->config=b->config;
        ok=b->type==XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR && s->display && s->context &&
            s->display==eglGetCurrentDisplay() && s->context==eglGetCurrentContext();
        if(ok && !s->config) {
            EGLint id=0,count=0;
            const bool queried=eglQueryContext(s->display,s->context,EGL_CONFIG_ID,&id);
            const EGLint queryError=queried?EGL_SUCCESS:eglGetError();
            if(queried && id>0) {
                EGLint wanted[]={EGL_CONFIG_ID,id,EGL_NONE};
                ok=eglChooseConfig(s->display,wanted,&s->config,1,&count) && count==1 && s->config;
            } else {
                // Chromium may supply an EGL_KHR_no_config_context. Keep
                // that context current and verify sharing before choosing
                // an ES3 RGBA8888 window config for the warp worker.
                ok=false;
                EGLint wanted[]={EGL_RENDERABLE_TYPE,0x40,EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,
                    EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,
                    EGL_SAMPLE_BUFFERS,0,EGL_CONFIG_CAVEAT,EGL_NONE,EGL_NONE};
                EGLConfig configs[128]{};
                if(eglChooseConfig(s->display,wanted,configs,128,&count))for(int i=0;i<count;++i) {
                    EGLint bits=0,samples=0;
                    if(!eglGetConfigAttrib(s->display,configs[i],EGL_BUFFER_SIZE,&bits) || bits!=32 ||
                       !eglGetConfigAttrib(s->display,configs[i],EGL_SAMPLE_BUFFERS,&samples) || samples)continue;
                    EGLint attr[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
                    auto test=eglCreateContext(s->display,configs[i],s->context,attr);
                    if(!test) { eglGetError();continue; }
                    eglDestroyContext(s->display,test);
                    s->config=configs[i];
                    ok=eglGetConfigAttrib(s->display,s->config,EGL_CONFIG_ID,&id);
                    if(ok)break;
                }
                LOG("XR_EGL configless candidates=%d shared=%d query=%#x",count,ok,queryError);
            }
            LOG("XR_EGL recovered=%d config_id=%d",ok,id);
        }
#ifndef PACIFIC_WARP
        if(ok)ok=setupGL(s);
#endif
    }
#ifdef GFX_VK
    else ok=wsi::bind(*static_cast<const XrGraphicsBindingVulkanKHR*>(binding));
#endif
    if(!ok) {
        if(s->program)glDeleteProgram(s->program);
        free(s);return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    }
    *out=session=s;
    return XR_SUCCESS;
}
void gfxDestroySession(HxSessionGfx *s) {
    if(!s) return;
    disconnect(s);
#ifdef GFX_VK
    if(s->vulkan) wsi::stop();
#endif
    if(s->program)glDeleteProgram(s->program);
    LOG("Session closed frames=%llu",(unsigned long long)s->frames);
    free(s);session=nullptr;
}
XrResult gfxEnumerateFormats(int64_t *formats,uint32_t capacity,uint32_t *count) {
#if PACIFIC_GL_SRGB
    if(!vkMode) {
        *count=2;
        if(!capacity)return XR_SUCCESS;
        if(capacity<2)return XR_ERROR_SIZE_INSUFFICIENT;
        formats[0]=GL_SRGB8_ALPHA8;
        formats[1]=GL_RGBA8;
        return XR_SUCCESS;
    }
#endif
    *count=1;
    if(capacity) formats[0]=vkMode?int64_t(VK_FORMAT_R8G8B8A8_UNORM):GL_RGBA8;
    return XR_SUCCESS;
}
XrResult gfxCreateSwapchain(HxSessionGfx *s,const XrSwapchainCreateInfo *ci,HxSwapchainGfx **out,uint32_t *count) {
    // wsi::images includes VK_IMAGE_USAGE_TRANSFER_SRC_BIT for all
    // Vulkan eyes. Let clients request that use for explicit readback.
    XrSwapchainUsageFlags usage=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    if(s->vulkan)usage|=XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT|XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT;
    else if(ci->usageFlags & XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT) {
        // glTexStorage2D creates immutable storage. A compatible view can
        // reinterpret its format only with texture-view support.
        GLint n=0;
        glGetIntegerv(GL_NUM_EXTENSIONS,&n);
        for(GLint i=0;i<n;++i) {
            const auto *name=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
            if(!name)continue;
            if((!strcmp(name,"GL_OES_texture_view") && eglGetProcAddress("glTextureViewOES")) ||
               (!strcmp(name,"GL_EXT_texture_view") && eglGetProcAddress("glTextureViewEXT"))) {
                usage|=XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT;
                break;
            }
        }
    }
    const XrSwapchainCreateFlags allowed =
#if PACIFIC_ORDERED
        XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
#else
        0;
#endif
    const uint32_t maxArray =
#if PACIFIC_ORDERED
        2;
#else
        1;
#endif
    using TextureView=void (*)(GLuint,GLenum,GLuint,GLenum,GLuint,GLuint,GLuint,GLuint);
    TextureView view=nullptr;
    const bool cube=ci->faceCount==6;
    if(cube && ci->arraySize!=1)return XR_ERROR_FEATURE_UNSUPPORTED;
    if(!s->vulkan && ci->arraySize==2) {
        GLint n=0;
        glGetIntegerv(GL_NUM_EXTENSIONS,&n);
        for(GLint i=0;i<n && !view;++i) {
            const auto *name=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
            if(!name)continue;
            if(!strcmp(name,"GL_OES_texture_view"))view=(TextureView)eglGetProcAddress("glTextureViewOES");
            if(!strcmp(name,"GL_EXT_texture_view"))view=(TextureView)eglGetProcAddress("glTextureViewEXT");
        }
        if(!view)return XR_ERROR_FEATURE_UNSUPPORTED;
    }
    uint32_t widthLimit=go_vk::maxExtent();
#if PACIFIC_ORDERED
    // A packed 4K equirectangular layer needs 32 MiB per image.
    // Preserve prior square and array limits, and reject a 4K square.
    if(ci->arraySize==1 && !cube && ci->height<=2048)widthLimit=PacificLayerWidth;
#endif
    if(!ci->arraySize || ci->arraySize>maxArray || (!cube && ci->faceCount!=1) || ci->sampleCount!=1 || ci->mipCount!=1 ||
       (ci->createFlags & ~allowed) || ci->width>widthLimit || ci->height>go_vk::maxExtent() ||
       (ci->usageFlags & ~usage))
        return XR_ERROR_FEATURE_UNSUPPORTED;
    auto sc=static_cast<HxSwapchainGfx*>(calloc(1,sizeof(HxSwapchainGfx)));
    if(!sc) return XR_ERROR_OUT_OF_MEMORY;
    sc->width=ci->width;sc->height=ci->height;
    bool ok=false;
    sc->arraySize=ci->arraySize;sc->cube=cube;
    sc->imageCount=(ci->createFlags&XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT)?1:EyeBuffers;
    if(!s->vulkan) {
        GLint prev=0,prevArray=0;
        GLenum target=cube?GL_TEXTURE_CUBE_MAP:GL_TEXTURE_2D;
        glGetIntegerv(cube?GL_TEXTURE_BINDING_CUBE_MAP:GL_TEXTURE_BINDING_2D,&prev);
        if(view)glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&prevArray);
        GLenum internal=GL_RGBA8;
#if PACIFIC_GL_SRGB
        sc->srgb=ci->format==GL_SRGB8_ALPHA8;
        if(sc->srgb)internal=GL_SRGB8_ALPHA8;
        LOG("XR_GL_FORMAT requested=%#llx storage=%#x",(unsigned long long)ci->format,internal);
#endif
        glGenTextures(sc->imageCount,sc->textures);
        auto init=[target](){
            glTexParameteri(target,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(target,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(target,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(target,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        };
        for(unsigned i=0;i<sc->imageCount;++i) {
            auto t=sc->textures[i];
            if(view) {
                glBindTexture(GL_TEXTURE_2D_ARRAY,t);
                glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,internal,sc->width,sc->height,2);
                glGenTextures(2,sc->slices[i]);
                for(unsigned e=0;e<2;++e) {
                    auto layer=sc->slices[i][e];
                    view(layer,GL_TEXTURE_2D,t,internal,0,1,e,1);
                    glBindTexture(GL_TEXTURE_2D,layer);
                    init();
                }
            } else {
                glBindTexture(target,t);
                glTexStorage2D(target,1,internal,sc->width,sc->height);
                init();
            }
        }
        if(view)glBindTexture(GL_TEXTURE_2D_ARRAY,prevArray);
        glBindTexture(target,prev);
        ok=glGetError()==GL_NO_ERROR;
    }
#ifdef GFX_VK
    else ok=wsi::images(sc,ci->usageFlags);
#endif
    if(!ok) { gfxDestroySwapchain(sc); return XR_ERROR_RUNTIME_FAILURE; }
    *out=sc;*count=sc->imageCount;
    LOG("Allocated %s eye %dx%d x%d",s->vulkan?"Vulkan":"GLES",sc->width,sc->height,int(sc->imageCount));
    if(sc->arraySize>1)LOG("XR_ARRAY slices=%u",sc->arraySize);
    return XR_SUCCESS;
}
void gfxDestroySwapchain(HxSwapchainGfx *sc) {
    if(!sc) return;
#ifdef PACIFIC_WARP
    warp::stop();
    for(auto sync:sc->consumed)if(sync)glDeleteSync(sync);
#endif
    if(!vkMode) {
        if(sc->arraySize==2)for(auto &slices:sc->slices)glDeleteTextures(2,slices);
        glDeleteTextures(EyeBuffers,sc->textures);
    }
#ifdef GFX_VK
    else wsi::destroyImages(sc);
#endif
    free(sc);
}
XrResult gfxEnumerateImages(HxSwapchainGfx *sc,uint32_t capacity,uint32_t *count,XrSwapchainImageBaseHeader *images) {
    *count=sc->imageCount;
    if(!capacity) return XR_SUCCESS;
    if(capacity<sc->imageCount) return XR_ERROR_SIZE_INSUFFICIENT;
    if(!images) return XR_ERROR_VALIDATION_FAILURE;
    for(unsigned i=0;i<sc->imageCount;++i) {
        if(vkMode) {
            auto &v=reinterpret_cast<XrSwapchainImageVulkanKHR*>(images)[i];
            if(v.type!=XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR) return XR_ERROR_VALIDATION_FAILURE;
            v.image=sc->images[i];
        } else {
            auto &v=reinterpret_cast<XrSwapchainImageOpenGLESKHR*>(images)[i];
            if(v.type!=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR) return XR_ERROR_VALIDATION_FAILURE;
            v.image=sc->textures[i];
        }
    }
    return XR_SUCCESS;
}
void gfxReleaseImage(HxSwapchainGfx*,uint32_t) {}
void gfxCompose(HxSessionGfx *g,const HxConfig& cfg,const XrPosef&,const HxComposeView *v,uint32_t count,
                const HxComposeQuad*,uint32_t,const HxPassthroughState&) {
    g->failed=false;
    if(!count || !g->window) {
#ifdef PACIFIC_WARP
        warp::stop();
#endif
        return;
    }
    if(count!=2 || !v[0].swapchain || !v[1].swapchain || v[0].imageIndex>=EyeBuffers || v[1].imageIndex>=EyeBuffers) {
        g->failed=true; return;
    }
    bool ok=false;
#ifdef PACIFIC_WARP
    ok=warp::publish(g,v,cfg.refreshHz);
    g->failed=!ok;
    if(ok && ++g->frames<=4)LOG("XR_SOURCE frame=%llu",(unsigned long long)g->frames);
#else
    if(!vkMode) ok=presentGL(g,v);
#ifdef GFX_VK
    else ok=wsi::compose(g->window,v);
#endif
    g->failed=!ok;
    if(ok) {
        ++g->frames;
        if(g->frames<=4 || g->frames%120==0) LOG("SF post %s frame=%llu eyeIndices=%u/%u",
            vkMode?"Vulkan":"GLES",(unsigned long long)g->frames,v[0].imageIndex,v[1].imageIndex);
    }
#endif
}
} // namespace hxp
