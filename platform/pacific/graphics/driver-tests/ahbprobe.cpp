// SPDX-License-Identifier: Apache-2.0
// ahbprobe: can this device allocate a hardware buffer with two layers and use it as an array
// texture, from GLES and from Vulkan?
//
// Why: for a WebXR projection layer with textureType "texture-array" (what an engine asks for
// when it renders both eyes in one pass with multiview), Chromium's Android OpenXR path
// allocates an AHardwareBuffer with layers = 2, usage GPU_SAMPLED_IMAGE | GPU_COLOR_OUTPUT,
// imports it as an EGLImage and binds that to GL_TEXTURE_2D_ARRAY
// (device/vr/openxr/android/openxr_graphics_binding_open_gles.cc, ResizeSharedBuffer). If any of
// those steps fails on this device, such a page gets no frames.
//
// Each case runs in its own process and prints one line. Nothing is written outside the process.
//   ahbprobe [--only NAME] [--size N]
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include "common.h"
#include <android/hardware_buffer.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#ifndef GL_OVR_multiview
#define GL_FRAMEBUFFER_INCOMPLETE_VIEW_TARGETS_OVR 0x9633
#endif

static const uint64_t U_ARRAY=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE|AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
static const uint64_t U_SCANOUT=U_ARRAY|AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;

struct Spec { const char *name; uint32_t layers; uint64_t usage; };
static uint32_t g_size=1024;

static AHardwareBuffer *alloc(const Spec &s,std::string &out) {
    AHardwareBuffer_Desc d{}; d.width=g_size; d.height=g_size; d.layers=s.layers;
    d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM; d.usage=s.usage;
    AHardwareBuffer *b=nullptr; int r=AHardwareBuffer_allocate(&d,&b);
    if(r || !b) { out+=fmt("alloc=fail(%d)",r); return nullptr; }
    AHardwareBuffer_Desc g{}; AHardwareBuffer_describe(b,&g);
    out+=fmt("alloc=ok got=%ux%u layers=%u stride=%u usage=0x%" PRIx64,g.width,g.height,g.layers,g.stride,(uint64_t)g.usage);
    return b;
}

// ---- GLES -------------------------------------------------------------------------------------
static bool has(const char *list,const char *name) {
    size_t n=strlen(name);
    for(const char *p=list;p && (p=strstr(p,name));p+=n) if((p==list || p[-1]==' ') && (p[n]==' ' || !p[n])) return true;
    return false;
}
struct Gl { EGLDisplay dpy; const char *glext,*eglext; };
static std::string glInit(Gl &g) {
    g.dpy=eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLint ma=0,mi=0;
    if(!eglInitialize(g.dpy,&ma,&mi)) return fmt("egl_init=fail(0x%x)",eglGetError());
    const EGLint ca[]={EGL_RENDERABLE_TYPE,0x40 /* ES3 */,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,
        EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig cfg; EGLint n=0;
    if(!eglChooseConfig(g.dpy,ca,&cfg,1,&n) || !n) return "egl_config=none";
    const EGLint pa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
    EGLSurface surf=eglCreatePbufferSurface(g.dpy,cfg,pa);
    const EGLint xa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    EGLContext ctx=eglCreateContext(g.dpy,cfg,EGL_NO_CONTEXT,xa);
    if(!eglMakeCurrent(g.dpy,surf,surf,ctx)) return fmt("egl_current=fail(0x%x)",eglGetError());
    g.glext=(const char *)glGetString(GL_EXTENSIONS); g.eglext=eglQueryString(g.dpy,EGL_EXTENSIONS);
    if(!g.glext) g.glext=""; if(!g.eglext) g.eglext="";
    return "";
}
static GLuint program(const char *vs,const char *fs,std::string &log) {
    GLuint p=glCreateProgram();
    for(int i=0;i<2;++i) {
        GLuint s=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER); const char *src=i?fs:vs;
        glShaderSource(s,1,&src,nullptr); glCompileShader(s);
        GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if(!ok) { char b[200]=""; glGetShaderInfoLog(s,sizeof b,nullptr,b); for(char *c=b;*c;++c) if(*c=='\n') *c=' '; log=fmt("%s shader: %s",i?"fragment":"vertex",b); return 0; }
        glAttachShader(p,s);
    }
    glLinkProgram(p); GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if(!ok) { log="link failed"; return 0; }
    return p;
}
static std::string pixel() {   // centre pixel of the bound read framebuffer
    uint8_t px[4]={0xee,0xee,0xee,0xee}; glReadPixels(g_size/2,g_size/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
    return fmt("%02x%02x%02x%02x",px[0],px[1],px[2],px[3]);
}

static std::string glInfo() {
    Gl g; std::string e=glInit(g); if(!e.empty()) return e;
    std::string out=fmt("renderer=\"%s\" version=\"%s\"",(const char *)glGetString(GL_RENDERER),(const char *)glGetString(GL_VERSION));
    for(const char *x:{"GL_OES_EGL_image","GL_EXT_EGL_image_array","GL_EXT_EGL_image_storage","GL_OES_EGL_image_external",
            "GL_OVR_multiview","GL_OVR_multiview2","GL_OVR_multiview_multisampled_render_to_texture",
            "GL_EXT_multisampled_render_to_texture","GL_EXT_multisampled_render_to_texture2"})
        out+=fmt(" %s=%d",x,has(g.glext,x));
    for(const char *x:{"EGL_KHR_image_base","EGL_ANDROID_image_native_buffer","EGL_ANDROID_get_native_client_buffer",
            "EGL_KHR_gl_texture_2D_image","EGL_KHR_surfaceless_context","EGL_KHR_mutable_render_buffer",
            "EGL_ANDROID_front_buffer_auto_refresh","EGL_ANDROID_presentation_time","EGL_ANDROID_get_frame_timestamps"})
        out+=fmt(" %s=%d",x,has(g.eglext,x));
    GLint v=0; glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&v); out+=fmt(" max_array_layers=%d",v);
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&v); out+=fmt(" max_texture_size=%d",v);
    return out;
}

static std::string glCase(const Spec &s) {
    std::string out; AHardwareBuffer *b=alloc(s,out); if(!b) return out;
    Gl g; std::string e=glInit(g); if(!e.empty()) return out+" "+e;
    auto getBuffer=(EGLClientBuffer(*)(const AHardwareBuffer *))eglGetProcAddress("eglGetNativeClientBufferANDROID");
    auto createImage=(EGLImageKHR(*)(EGLDisplay,EGLContext,EGLenum,EGLClientBuffer,const EGLint *))eglGetProcAddress("eglCreateImageKHR");
    auto bindImage=(void(*)(GLenum,void *))eglGetProcAddress("glEGLImageTargetTexture2DOES");
    auto multiview=(void(*)(GLenum,GLenum,GLuint,GLint,GLint,GLsizei))eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    if(!getBuffer || !createImage || !bindImage) return out+" egl_entry_points=missing";
    EGLClientBuffer cb=getBuffer(b);
    if(!cb) return out+fmt(" client_buffer=fail(0x%x)",eglGetError());
    const EGLint ia[]={EGL_IMAGE_PRESERVED_KHR,EGL_FALSE,EGL_NONE};
    EGLImageKHR img=createImage(g.dpy,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,cb,ia);
    if(img==EGL_NO_IMAGE_KHR) return out+fmt(" egl_image=fail(0x%x)",eglGetError());
    out+=" egl_image=ok";
    const bool arr=s.layers>1; const GLenum target=arr?GL_TEXTURE_2D_ARRAY:GL_TEXTURE_2D;
    GLuint tex=0; glGenTextures(1,&tex); glBindTexture(target,tex);
    while(glGetError()) {}
    bindImage(target,img);
    GLenum err=glGetError(); out+=fmt(" bind_%s=0x%x",arr?"array":"2d",err);   // 0x0 is success
    if(err) return out;
    glTexParameteri(target,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(target,GL_TEXTURE_MAG_FILTER,GL_NEAREST);

    // 1. Each layer as a colour attachment: clear to its own colour, read back.
    GLuint fbo=0; glGenFramebuffers(1,&fbo); glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,g_size,g_size);
    auto attach=[&](uint32_t l) {
        if(arr) glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,tex,0,l);
        else glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER);
    };
    bool layersOk=true;
    for(uint32_t l=0;l<s.layers;++l) {
        GLenum st=attach(l);
        if(st!=GL_FRAMEBUFFER_COMPLETE) { out+=fmt(" layer%u_fbo=0x%x",l,st); layersOk=false; continue; }
        glClearColor(l?0.f:1.f,l?1.f:0.f,0.f,1.f); glClear(GL_COLOR_BUFFER_BIT);
        out+=fmt(" layer%u_clear=%s(expect %s)",l,pixel().c_str(),l?"00ff00ff":"ff0000ff");
    }
    if(arr && layersOk) { attach(0); out+=fmt(" layer0_after=%s(expect ff0000ff)",pixel().c_str()); }
    out+=fmt(" err=0x%x",glGetError());

    // 2. Sampled, the way a compositor reads it: draw each layer into the 16x16 surface.
    {
        std::string log;
        const char *vs="#version 300 es\nvoid main(){ vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2)); gl_Position=vec4(p*2.0-1.0,0.0,1.0); }";
        const char *fa="#version 300 es\nprecision mediump float; uniform mediump sampler2DArray t; uniform float layer; out vec4 o; void main(){ o=texture(t,vec3(0.5,0.5,layer)); }";
        const char *f2="#version 300 es\nprecision mediump float; uniform sampler2D t; uniform float layer; out vec4 o; void main(){ o=texture(t,vec2(0.5,0.5)); }";
        GLuint p=program(vs,arr?fa:f2,log);
        if(!p) out+=" sample=("+log+")";
        else {
            glBindFramebuffer(GL_FRAMEBUFFER,0); glViewport(0,0,16,16); glUseProgram(p);
            glActiveTexture(GL_TEXTURE0); glBindTexture(target,tex); glUniform1i(glGetUniformLocation(p,"t"),0);
            for(uint32_t l=0;l<s.layers;++l) {
                glUniform1f(glGetUniformLocation(p,"layer"),(float)l);
                glClearColor(0,0,1,1); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,3);
                uint8_t px[4]={0xee,0xee,0xee,0xee}; glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
                out+=fmt(" sample%u=%02x%02x%02x%02x",l,px[0],px[1],px[2],px[3]);
            }
            out+=fmt(" err=0x%x",glGetError());
        }
    }

    // 3. Both layers in one pass with multiview, the way a WebXR engine draws into it.
    if(arr) {
        const bool mv2=has(g.glext,"GL_OVR_multiview2"), mv=has(g.glext,"GL_OVR_multiview");
        if(!multiview || !(mv || mv2)) out+=" multiview=unavailable";
        else {
            GLuint f2=0; glGenFramebuffers(1,&f2); glBindFramebuffer(GL_DRAW_FRAMEBUFFER,f2);
            multiview(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,tex,0,0,2);
            GLenum st=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER), e2=glGetError();
            out+=fmt(" multiview_fbo=0x%x(err 0x%x)",st,e2);   // 0x8cd5 is complete
            if(st==GL_FRAMEBUFFER_COMPLETE) {
                std::string log;
                std::string vs=std::string("#version 300 es\n#extension ")+(mv2?"GL_OVR_multiview2":"GL_OVR_multiview")+
                    " : require\nlayout(num_views=2) in;\nflat out mediump int v;\nvoid main(){ v=int(gl_ViewID_OVR); "
                    "vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2)); gl_Position=vec4(p*2.0-1.0,0.0,1.0); }";
                const char *fs="#version 300 es\nprecision mediump float; flat in mediump int v; out vec4 o; void main(){ o=(v==0)?vec4(0.0,0.0,1.0,1.0):vec4(1.0,1.0,0.0,1.0); }";
                GLuint p=program(vs.c_str(),fs,log);
                if(!p) out+=" multiview_draw=("+log+")";
                else {
                    glViewport(0,0,g_size,g_size); glUseProgram(p); glDrawArrays(GL_TRIANGLES,0,3); glFinish();
                    out+=fmt(" multiview_draw_err=0x%x",glGetError());
                    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
                    for(uint32_t l=0;l<2;++l) { attach(l); out+=fmt(" view%u=%s(expect %s)",l,pixel().c_str(),l?"ffff00ff":"0000ffff"); }
                }
            }
        }
    }
    return out;
}

// ---- Vulkan -----------------------------------------------------------------------------------
static std::string vkCase(const Spec &s) {
    std::string out; AHardwareBuffer *b=alloc(s,out); if(!b) return out;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1; app.pApplicationName="pacific-driver-tests";
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo=&app;
    VkInstance inst; CHECK(vkCreateInstance(&ici,nullptr,&inst));
    uint32_t n=1; VkPhysicalDevice gpu{}; vkEnumeratePhysicalDevices(inst,&n,&gpu);
    if(!gpu) return out+" vk_device=none";
    const char *AHB=VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME;
    if(!hasExt(gpu,AHB)) return out+" vk_ahb_extension=0";
    const VkImageUsageFlags usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    // What the driver says it can import, before trying.
    VkPhysicalDeviceExternalImageFormatInfo ei{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    ei.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    VkPhysicalDeviceImageFormatInfo2 fi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,&ei};
    fi.format=VK_FORMAT_R8G8B8A8_UNORM; fi.type=VK_IMAGE_TYPE_2D; fi.tiling=VK_IMAGE_TILING_OPTIMAL; fi.usage=usage;
    VkExternalImageFormatProperties ep{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 fp{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,&ep};
    VkResult r=vkGetPhysicalDeviceImageFormatProperties2(gpu,&fi,&fp);
    out+=fmt(" format_query=%d max_array_layers=%u external_features=0x%x",(int)r,fp.imageFormatProperties.maxArrayLayers,
        ep.externalMemoryProperties.externalMemoryFeatures);

    uint32_t qn=0; vkGetPhysicalDeviceQueueFamilyProperties(gpu,&qn,nullptr);
    std::vector<VkQueueFamilyProperties> q(qn); vkGetPhysicalDeviceQueueFamilyProperties(gpu,&qn,q.data());
    uint32_t family=0; for(uint32_t i=0;i<qn;++i) if(q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT) { family=i; break; }
    float pr=1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex=family; qi.queueCount=1; qi.pQueuePriorities=&pr;
    std::vector<const char *> ext{AHB};
    for(const char *x:{"VK_KHR_sampler_ycbcr_conversion","VK_KHR_external_memory","VK_EXT_queue_family_foreign","VK_KHR_dedicated_allocation",
            "VK_KHR_maintenance1","VK_KHR_bind_memory2","VK_KHR_get_memory_requirements2"}) if(hasExt(gpu,x)) ext.push_back(x);
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount=1; di.pQueueCreateInfos=&qi;
    di.enabledExtensionCount=ext.size(); di.ppEnabledExtensionNames=ext.data();
    VkDevice dev; r=vkCreateDevice(gpu,&di,nullptr,&dev);
    if(r) return out+fmt(" device=%d",(int)r);
    auto getProps=(PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(dev,"vkGetAndroidHardwareBufferPropertiesANDROID");
    if(!getProps) return out+" vk_entry_point=missing";
    VkAndroidHardwareBufferFormatPropertiesANDROID fpa{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
    VkAndroidHardwareBufferPropertiesANDROID pa{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,&fpa};
    r=getProps(dev,b,&pa);
    out+=fmt(" buffer_props=%d size=%" PRIu64 " types=0x%x format=%d external_format=%" PRIu64 " features=0x%x",(int)r,
        (uint64_t)pa.allocationSize,pa.memoryTypeBits,(int)fpa.format,(uint64_t)fpa.externalFormat,fpa.formatFeatures);
    if(r) return out;
    if(fpa.format==VK_FORMAT_UNDEFINED) return out+" image=skipped(no Vulkan format)";

    VkExternalMemoryImageCreateInfo em{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    em.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&em}; ii.imageType=VK_IMAGE_TYPE_2D; ii.format=fpa.format;
    ii.extent={g_size,g_size,1}; ii.mipLevels=1; ii.arrayLayers=s.layers; ii.samples=VK_SAMPLE_COUNT_1_BIT;
    ii.tiling=VK_IMAGE_TILING_OPTIMAL; ii.usage=usage; ii.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage img; r=vkCreateImage(dev,&ii,nullptr,&img); out+=fmt(" image=%d",(int)r); if(r) return out;
    VkImportAndroidHardwareBufferInfoANDROID imp{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID}; imp.buffer=b;
    VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,&imp}; ded.image=img;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&ded}; ai.allocationSize=pa.allocationSize;
    ai.memoryTypeIndex=0; while(ai.memoryTypeIndex<32 && !(pa.memoryTypeBits>>ai.memoryTypeIndex&1)) ++ai.memoryTypeIndex;
    VkDeviceMemory mem; r=vkAllocateMemory(dev,&ai,nullptr,&mem); out+=fmt(" import=%d",(int)r); if(r) return out;
    r=vkBindImageMemory(dev,img,mem,0); out+=fmt(" bind=%d",(int)r); if(r) return out;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; vi.image=img; vi.format=fpa.format;
    vi.viewType=s.layers>1?VK_IMAGE_VIEW_TYPE_2D_ARRAY:VK_IMAGE_VIEW_TYPE_2D; vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,s.layers};
    VkImageView view; r=vkCreateImageView(dev,&vi,nullptr,&view); out+=fmt(" view=%d",(int)r); if(r) return out;

    // Clear each layer to its own colour and copy one texel of each back.
    VkQueue queue; vkGetDeviceQueue(dev,family,0,&queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex=family;
    VkCommandPool pool; CHECK(vkCreateCommandPool(dev,&pi,nullptr,&pool));
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size=64; bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buf; CHECK(vkCreateBuffer(dev,&bi,nullptr,&buf));
    VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev,buf,&mr);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(gpu,&mp);
    VkMemoryAllocateInfo ba{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ba.allocationSize=mr.size; ba.memoryTypeIndex=~0u;
    for(uint32_t i=0;i<mp.memoryTypeCount;++i) if((mr.memoryTypeBits>>i&1) && (mp.memoryTypes[i].propertyFlags&HOST)==HOST) { ba.memoryTypeIndex=i; break; }
    if(ba.memoryTypeIndex==~0u) return out+" readback=skipped(no host-visible memory)";
    VkDeviceMemory bm; CHECK(vkAllocateMemory(dev,&ba,nullptr,&bm)); CHECK(vkBindBufferMemory(dev,buf,bm,0));
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool=pool; ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount=1;
    VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(dev,&ca,&cb));
    VkCommandBufferBeginInfo bg{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CHECK(vkBeginCommandBuffer(cb,&bg));
    auto move=[&](VkImageLayout from,VkImageLayout to) {
        VkImageMemoryBarrier m{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; m.oldLayout=from; m.newLayout=to; m.image=img;
        m.srcQueueFamilyIndex=m.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; m.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,s.layers};
        m.srcAccessMask=from==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_TRANSFER_WRITE_BIT;
        m.dstAccessMask=to==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL?VK_ACCESS_TRANSFER_WRITE_BIT:VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&m);
    };
    move(VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for(uint32_t l=0;l<s.layers;++l) {
        VkClearColorValue c{}; c.float32[0]=l?0.f:1.f; c.float32[1]=l?1.f:0.f; c.float32[3]=1.f;
        VkImageSubresourceRange rg{VK_IMAGE_ASPECT_COLOR_BIT,0,1,l,1};
        vkCmdClearColorImage(cb,img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&c,1,&rg);
    }
    move(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    for(uint32_t l=0;l<s.layers;++l) {
        VkBufferImageCopy cp{}; cp.bufferOffset=l*4; cp.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,l,1};
        cp.imageOffset={(int32_t)g_size/2,(int32_t)g_size/2,0}; cp.imageExtent={1,1,1};
        vkCmdCopyImageToBuffer(cb,img,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buf,1,&cp);
    }
    CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cb;
    CHECK(vkQueueSubmit(queue,1,&si,VK_NULL_HANDLE)); CHECK(vkQueueWaitIdle(queue));
    void *ptr=nullptr; CHECK(vkMapMemory(dev,bm,0,VK_WHOLE_SIZE,0,&ptr));
    for(uint32_t l=0;l<s.layers;++l) {
        const uint8_t *px=static_cast<const uint8_t *>(ptr)+l*4;
        out+=fmt(" layer%u_clear=%02x%02x%02x%02x(expect %s)",l,px[0],px[1],px[2],px[3],l?"00ff00ff":"ff0000ff");
    }
    return out;
}

int main(int argc,char **argv) {
    const char *only=nullptr;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--only") && i+1<argc) only=argv[++i];
        else if(!strcmp(argv[i],"--size") && i+1<argc) g_size=atoi(argv[++i]);
        else { fprintf(stderr,"usage: ahbprobe [--only NAME] [--size N]\n"); return 2; }
    }
    if(g_size<16 || g_size>4096) { fprintf(stderr,"--size 16..4096\n"); return 2; }
    // one_layer is the control: the path every non-array WebXR session already uses.
    const Spec specs[]={{"one_layer_scanout",1,U_SCANOUT},{"one_layer",1,U_ARRAY},{"two_layers",2,U_ARRAY},{"two_layers_scanout",2,U_SCANOUT}};
    int notOk=0;
    auto emit=[&](const std::string &name,const std::string &r) {
        if(only && name!=only) return;
        printf("case %s size=%u %s\n",name.c_str(),g_size,r.c_str()); fflush(stdout);
        if(r.find("signal ")==0 || r.find("error ")==0 || r=="timeout" || r.find("fail")!=std::string::npos) ++notOk;
    };
    auto wanted=[&](const std::string &name) { return !only || name==only; };
    if(wanted("gl_info")) emit("gl_info",runCase([]{ return glInfo(); }));
    for(const Spec &s:specs) {
        std::string a=std::string("alloc_")+s.name, g=std::string("gl_")+s.name, v=std::string("vk_")+s.name;
        if(wanted(a)) emit(a,runCase([&]{ std::string o; alloc(s,o); return o; }));
        if(wanted(g)) emit(g,runCase([&]{ return glCase(s); }));
        if(wanted(v)) emit(v,runCase([&]{ return vkCase(s); }));
    }
    printf("summary cases_with_fail_or_crash=%d (wrong colours and GL errors are not counted: read the lines)\n",notOk);
    return 0;
}
