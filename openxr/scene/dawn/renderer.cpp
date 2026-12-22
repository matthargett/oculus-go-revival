#include "prism.h"
#include "stereo.h"
#include <EGL/eglext.h>
#include "shader.h"

namespace prism {
namespace {
struct Render {
    wgpu::RenderPipeline trace,bounce,warp;
    wgpu::Buffer constants[2];
    wgpu::BindGroup bindScene, bindBounce, bindWarp[2];
    wgpu::Texture array, lit;
    wgpu::TextureView left,right,litLeft,litRight;
    wgpu::TextureView out[2][count];
};
static Render r;
static std::unique_ptr<DawnState> state;
static XrGraphicsBindingOpenGLESAndroidKHR egl;

wgpu::RenderPipeline makePipeline(const wgpu::Device& dev, const wgpu::ShaderModule& shader,
                                  const char *vertex, const char *fragment) {
    wgpu::ColorTargetState rgba{.format=wgpu::TextureFormat::RGBA8Unorm};
    wgpu::FragmentState frag{.module=shader,.entryPoint=fragment,.targetCount=1,.targets=&rgba};
    wgpu::RenderPipelineDescriptor desc{.vertex={.module=shader,.entryPoint=vertex},.fragment=&frag};
    return dev.CreateRenderPipeline(&desc);
}
bool wrap(const wgpu::Device& dev, GLuint texture, wgpu::TextureView& view) {
    auto create=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    auto destroy=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    if(!create || !destroy) return false;
    EGLint attribs[]={EGL_GL_TEXTURE_LEVEL_KHR,0,EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
    EGLImageKHR shared=create(egl.display,egl.context,EGL_GL_TEXTURE_2D_KHR,
                              reinterpret_cast<EGLClientBuffer>(uintptr_t(texture)),attribs);
    if(!shared){ERR("EGL image creation on %u failed %#x",texture,eglGetError());return false;}
    WGPUTextureDescriptor d=WGPU_TEXTURE_DESCRIPTOR_INIT;
    d.size={uint32_t(width),uint32_t(height),1}; d.format=WGPUTextureFormat_RGBA8Unorm;
    d.usage=WGPUTextureUsage_RenderAttachment;
    dawn::native::opengl::ExternalImageDescriptorEGLImage desc;
    desc.image=shared;
    desc.cTextureDescriptor=&d;
    desc.isInitialized=false;
    auto image=wgpu::Texture::Acquire(dawn::native::opengl::WrapExternalEGLImage(dev.Get(),&desc));
    destroy(egl.display,shared);
    if(!image) return false;
    view=image.CreateView();
    return !!view;
}
void pass(const wgpu::CommandEncoder& enc,const wgpu::TextureView& view,
          const wgpu::RenderPipeline& pipeline={},const wgpu::BindGroup& bind={}){
    wgpu::RenderPassColorAttachment color{.view=view, .loadOp=wgpu::LoadOp::Clear, .storeOp=wgpu::StoreOp::Store};
    wgpu::RenderPassDescriptor desc{.colorAttachmentCount=1,.colorAttachments=&color};
    auto p=enc.BeginRenderPass(&desc);
    if(pipeline) {
        p.SetPipeline(pipeline);
        p.SetBindGroup(0,bind);
        p.Draw(3);
    }
    p.End();
}
} // namespace
const void *binding(){return &egl;}
static bool initContext(){
    state=std::make_unique<DawnState>();
    stereo::usedRobustExt=false;
    if(!state->start(WGPUBackendType_OpenGLES,stereo::resolve)) return false;
    if(stereo::usedRobustExt) {
        GLboolean robust=GL_FALSE;
        glGetBooleanv(GL_CONTEXT_ROBUST_ACCESS_EXT,&robust);
        if(glGetError()!=GL_NO_ERROR || !robust) {
            ERR("Dawn needs a robust GL context after the EGL EXT retry");
            return false;
        }
        LOG("Verified robust GL access after EGL EXT retry");
    }
    egl.type=XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR;
    egl.context=eglGetCurrentContext();
    egl.display=eglGetCurrentDisplay();
    EGLint configID=0;
    if(!egl.context || !egl.display || !eglQueryContext(egl.display,egl.context,EGL_CONFIG_ID,&configID)) {
        ERR("No Dawn GL context available"); return false;
    }
    const EGLint byId[]={EGL_CONFIG_ID,configID,EGL_NONE};
    const EGLint any[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT_KHR,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,
        EGL_ALPHA_SIZE,8,EGL_SAMPLES,0,EGL_NONE};
    EGLint n=0;
    if(!eglChooseConfig(egl.display,configID?byId:any,&egl.config,1,&n) || n!=1) return false;
    const auto *ext=reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    stereo::mv.attach=(PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    LOG("Dawn EGL context=%p config=%d",egl.context,configID);
    return ext && strstr(ext,"GL_OVR_multiview2") && stereo::mv.attach;
}
bool init(XrInstance xr,XrSystemId id){
    PFN_xrGetOpenGLESGraphicsRequirementsKHR req=nullptr;
    XR(xrGetInstanceProcAddr(xr,"xrGetOpenGLESGraphicsRequirementsKHR",reinterpret_cast<PFN_xrVoidFunction*>(&req)));
    XrGraphicsRequirementsOpenGLESKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR(req(xr,id,&limits));
    return initContext();
}

static bool initScene(const GLuint textures[2][count],const uint32_t sizes[2]){
    wgpu::Device dev(state->device);
    wgpu::ShaderSourceWGSL source;
    source.code=prismShader;
    wgpu::ShaderModuleDescriptor module{.nextInChain=&source};
    auto shader=dev.CreateShaderModule(&module);
    if(state->errors) return false;
    stereo::mv.compiling=true;
    r.trace=makePipeline(dev,shader,"vs","shade");
    r.bounce=makePipeline(dev,shader,"vs","bounceAt");
    stereo::mv.compiling=false;
    r.warp=makePipeline(dev,shader,"warp","resolve");
    LOG("Dawn stereo vertex translated=%d",stereo::mv.translated);
    if(!stereo::mv.translated || state->errors) return false;
    wgpu::TextureDescriptor td{.usage=wgpu::TextureUsage::RenderAttachment|wgpu::TextureUsage::TextureBinding,
        .size={uint32_t(inner),uint32_t(innerHeight),2},.format=wgpu::TextureFormat::RGBA8Unorm};
    r.array=dev.CreateTexture(&td);
    wgpu::TextureViewDescriptor layer{.dimension=wgpu::TextureViewDimension::e2D,.arrayLayerCount=1,
                                     .usage=wgpu::TextureUsage::RenderAttachment};
    r.left=r.array.CreateView(&layer);
    layer.baseArrayLayer=1;
    r.right=r.array.CreateView(&layer);
    r.lit=dev.CreateTexture(&td);
    r.litRight=r.lit.CreateView(&layer);
    layer.baseArrayLayer=0;
    r.litLeft=r.lit.CreateView(&layer);
    auto full=r.array.CreateView();
    auto lit=r.lit.CreateView();
    wgpu::SamplerDescriptor sampling{.addressModeU=wgpu::AddressMode::ClampToEdge,
        .addressModeV=wgpu::AddressMode::ClampToEdge,
        .magFilter=wgpu::FilterMode::Linear,.minFilter=wgpu::FilterMode::Linear};
    auto sampler=dev.CreateSampler(&sampling);
    for(int eye=0;eye<2;++eye){
        wgpu::BufferDescriptor data{.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst,.size=sizeof(Frame)};
        r.constants[eye]=dev.CreateBuffer(&data);
        wgpu::BindGroupEntry entries[3]={{.binding=0,.buffer=r.constants[eye]},
                                         {.binding=1,.textureView=full},{.binding=2,.sampler=sampler}};
        wgpu::BindGroupDescriptor scene{.layout=r.trace.GetBindGroupLayout(0),.entryCount=1,.entries=entries};
        if(!eye) r.bindScene=dev.CreateBindGroup(&scene);
        if(!eye) {
            wgpu::BindGroupDescriptor bounce{.layout=r.bounce.GetBindGroupLayout(0),.entryCount=3,.entries=entries};
            r.bindBounce=dev.CreateBindGroup(&bounce);
        }
        entries[1].textureView=lit;
        wgpu::BindGroupDescriptor warp{.layout=r.warp.GetBindGroupLayout(0),.entryCount=3,.entries=entries};
        r.bindWarp[eye]=dev.CreateBindGroup(&warp);
        for(uint32_t j=0;j<sizes[eye];++j)
            if(!wrap(dev,textures[eye][j],r.out[eye][j])) return false;
    }
    // Mark both layers initialized in Dawn before the scoped multiview pass.
    auto enc=dev.CreateCommandEncoder();
    pass(enc,r.left); pass(enc,r.right);
    pass(enc,r.litLeft); pass(enc,r.litRight);
    auto cb=enc.Finish();
    wgpu::Queue(state->queue).Submit(1,&cb);
    LOG("Dawn ready, stereo array=%u, imported %u EGLImages",stereo::mv.texture[0],sizes[0]+sizes[1]);
    return !state->errors;
}
bool images(XrSwapchain eyes[2]){
    GLuint textures[2][count]{};
    uint32_t sizes[2]{};
    for (int eye=0;eye<2;++eye){
        XrSwapchainImageOpenGLESKHR set[count]{};
        for(auto& im:set) im.type=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
        uint32_t n=0;
        XR(xrEnumerateSwapchainImages(eyes[eye],count,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(set)));
        if(n<2 || n>count) return false;
        sizes[eye]=n;
        for(uint32_t j=0;j<n;++j) textures[eye][j]=set[j].image;
    }
    return initScene(textures,sizes);
}
bool draw(const Frame &frame,const uint32_t indices[2]){
    wgpu::Device dev(state->device);
    wgpu::Queue queue(state->queue);
    Frame data=frame;
    for(int i=0;i<2;++i) {
        data.opts[3]=float(i);
        queue.WriteBuffer(r.constants[i],0,&data,sizeof(data));
    }
    auto enc=dev.CreateCommandEncoder();
    pass(enc,r.left,r.trace,r.bindScene);
    pass(enc,r.litLeft,r.bounce,r.bindBounce);
    for(int i=0;i<2;++i) pass(enc,r.out[i][indices[i]],r.warp,r.bindWarp[i]);
    auto cb=enc.Finish();
    stereo::mv.drawing=true;
    queue.Submit(1,&cb);
    stereo::mv.drawing=false;
    wgpuInstanceProcessEvents(state->instance);
    auto error=glGetError();
    if(error || state->errors || stereo::mv.attached!=3) {
        ERR("Dawn submission failure GL=%#x validation=%d views=%u",error,state->errors.load(),stereo::mv.attached);
        return false;
    }
    return true;
}
void shutdownImages(){
    if(egl.context) glFinish();
    r={};
}
void shutdown(){
    if(state) { state->stop(); state.reset(); }
    stereo::mv={};
    egl={};
}
} // namespace prism
