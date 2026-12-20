// SPDX-License-Identifier: GPL-3.0-only
#include "prism.h"
#include "frame.h"
#include "dawn-encode-mode.h"
#if PRISM_DAWN_ENCODE
#include "encode.h"
#endif
#include "start.h"
#include <dawn/native/VulkanBackend.h>
#include "shader.h"
#include "vk-bridge.h"
#include <memory>
#ifdef PRISM_DAWN_VERIFY
#include "verify-eyes.h"
#endif

namespace prism {
namespace {
struct Render {
    wgpu::RenderPipeline pipeline[3];
    wgpu::Texture image[3];
    wgpu::TextureView view[3][2];
    wgpu::Buffer uniform[2];
    wgpu::BindGroup group[3][2];
};
static Render r;
static std::unique_ptr<DawnState> state;
static unsigned frames;
}
const void* binding(){return &bridge::binding;}

bool init(XrInstance xr,XrSystemId id){
    bridge::xr=xr;bridge::systemId=id;
#define GET(member,name) XR(xrGetInstanceProcAddr(xr, "xr" #name, reinterpret_cast<PFN_xrVoidFunction*>(&member)))
    PFN_xrGetVulkanGraphicsRequirements2KHR query;
    GET(query,GetVulkanGraphicsRequirements2KHR);
    GET(bridge::getPhysical,GetVulkanGraphicsDevice2KHR);
    GET(bridge::createInstance,CreateVulkanInstanceKHR);
    GET(bridge::createDevice,CreateVulkanDeviceKHR);
#undef GET
    XrGraphicsRequirementsVulkanKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(query(xr,id,&limits));
    auto version=XR_MAKE_VERSION(1,1,0);
    if(limits.minApiVersionSupported>version || limits.maxApiVersionSupported<version)return false;
    state=std::make_unique<DawnState>();
    if(!state->start(WGPUBackendType_Vulkan,nullptr))return false;
    auto inst=dawn::native::vulkan::GetInstance(state->device);
    if(!inst || inst!=bridge::binding.instance || !bridge::queue || !bridge::originalDevice){
        ERR("DVK missing shared enable2 device/queue");return false;
    }
    LOG("Dawn Vulkan ready: enable2 matched instance, device, graphics queue");
#if PRISM_DAWN_ENCODE
    LOG("DVK pre-encode enabled");
#endif
#ifdef PRISM_DAWN_EYE_UNIFORM
    LOG("DVK eye uniform for separate draws");
#endif
    return true;
}

bool images(XrSwapchain eyes[2]){
    if(width!=1280 || height!=1440 || inner!=640 || innerHeight!=720)return false;
    for(unsigned e=0;e<2;++e){
        XrSwapchainImageVulkanKHR set[count]{};
        for(auto& image:set)image.type=XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
        auto& n=bridge::available[e];
        XR(xrEnumerateSwapchainImages(eyes[e],count,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(set)));
        if(!n || n>count)return false;
        for(unsigned i=0;i<n;++i){
            auto& dst=bridge::eye[e][i];
            dst.image=set[i].image;
            VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            ci.image=dst.image;ci.viewType=VK_IMAGE_VIEW_TYPE_2D;ci.format=VK_FORMAT_R8G8B8A8_UNORM;
            ci.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            if(!dst.image || vkCreateImageView(bridge::binding.device,&ci,nullptr,&dst.view)!=VK_SUCCESS)return false;
        }
    }
    wgpu::Device dev(state->device);
    wgpu::ShaderSourceWGSL source;source.code=prismShader;
    wgpu::ShaderModuleDescriptor module{.nextInChain=&source};
    auto shader=dev.CreateShaderModule(&module);
    const char* frag[]={"shade","bounceAt","resolve"};
    for(unsigned i=0;i<3;++i){
        wgpu::ColorTargetState rgba{.format=wgpu::TextureFormat::RGBA8Unorm};
        wgpu::FragmentState fs{.module=shader,.entryPoint=frag[i],.targetCount=1,.targets=&rgba};
        wgpu::RenderPipelineDescriptor desc{.vertex={.module=shader,.entryPoint=i==2?"warp":"vs"},.fragment=&fs};
        r.pipeline[i]=dev.CreateRenderPipeline(&desc);
        if(!r.pipeline[i] || state->errors)return false;
        wgpu::TextureDescriptor td{.usage=wgpu::TextureUsage::RenderAttachment,
           .size={1280,1440,1},.format=wgpu::TextureFormat::RGBA8Unorm};
        if(i<2){td.size={640,720,2};td.usage|=wgpu::TextureUsage::TextureBinding;}
        r.image[i]=dev.CreateTexture(&td);
        for(unsigned e=0;e<(i==2?1:2);++e){
            wgpu::TextureViewDescriptor layer{.dimension=wgpu::TextureViewDimension::e2D,.baseArrayLayer=e,.arrayLayerCount=1};
            r.view[i][e]=r.image[i].CreateView(&layer);
        }
    }
    wgpu::SamplerDescriptor sample{.magFilter=wgpu::FilterMode::Linear,.minFilter=wgpu::FilterMode::Linear};
    auto sampler=dev.CreateSampler(&sample);
    for(unsigned e=0;e<2;++e){
        wgpu::BufferDescriptor data{.usage=wgpu::BufferUsage::Uniform|wgpu::BufferUsage::CopyDst,.size=sizeof(Frame)};
        r.uniform[e]=dev.CreateBuffer(&data);
        for(unsigned i=0;i<3;++i){
            wgpu::BindGroupEntry entries[3]={{.binding=0,.buffer=r.uniform[e]},
                {.binding=1},{.binding=2,.sampler=sampler}};
            if(i)entries[1].textureView=r.image[i-1].CreateView();
            wgpu::BindGroupDescriptor bg{.layout=r.pipeline[i].GetBindGroupLayout(0),.entryCount=i?3u:1u,.entries=entries};
            r.group[i][e]=dev.CreateBindGroup(&bg);
        }
    }
    LOG("DVK acquired swapchains n=%u/%u WGSL validation errors=%d",bridge::available[0],bridge::available[1],state->errors.load());
    return !state->errors;
}

static void recordPasses(wgpu::CommandEncoder& enc){
    for(unsigned i=0;i<3;++i)for(unsigned e=0;e<2;++e){
        wgpu::RenderPassColorAttachment color{.view=r.view[i][i==2?0:e],.loadOp=wgpu::LoadOp::Clear,.storeOp=wgpu::StoreOp::Store};
        wgpu::RenderPassDescriptor desc{.colorAttachmentCount=1,.colorAttachments=&color};
        auto pass=enc.BeginRenderPass(&desc);
        pass.SetPipeline(r.pipeline[i]);
        pass.SetBindGroup(0,r.group[i][e]);
#ifdef PRISM_DAWN_EYE_UNIFORM
        pass.Draw(3);
#else
        pass.Draw(3,1,0,i==2?0:e);
#endif
        pass.End();
    }
}

#if PRISM_DAWN_ENCODE
// The pinned Vulkan backend only retains CPU commands in Finish. It binds
// the acquired targets later, in Queue::SubmitImpl during RecordCommands.
wgpu::CommandBuffer encodeFrame(){
    if(!state || !state->device || state->errors)return {};
    wgpu::Device dev(state->device);
    auto enc=dev.CreateCommandEncoder();
    if(!enc)return {};
    recordPasses(enc);
    auto cb=enc.Finish();
    if(state->errors)return {};
    return cb;
}

bool drawEncoded(const Frame& f,const uint32_t indices[2],wgpu::CommandBuffer cb){
    if(!cb || state->errors || bridge::bad)return false;
#else
bool draw(const Frame& f,const uint32_t indices[2]){
    wgpu::Device dev(state->device);
#endif
    wgpu::Queue queue(state->queue);
    bridge::Submission s{};
    for(unsigned e=0;e<2;++e){
        if(indices[e]>=bridge::available[e])return false;
        s.targets[e]=&bridge::eye[e][indices[e]];
        auto data=eyeData(f,e);
#ifdef PRISM_DAWN_COMPARE
        // Bench only. Repeat the exact same two inputs across separate
        // verification APKs. Never use for tracking or performance tests.
        if(frames==7 || frames==27){
            const bool second=frames==27;
            Frame test{};
            for(unsigned j=0;j<2;++j){
                test.eye[j][0]=j?0.032f:-0.032f;
                test.rot[j][0]=second?-0.158f:0.102f;
                test.rot[j][3]=second?0.987438f:0.994784f;
                test.tan[j][0]=j?-0.96f:-0.91f;
                test.tan[j][1]=j?0.91f:0.96f;
                test.tan[j][2]=-1.02f;
                test.tan[j][3]=1.01f;
            }
            test.opts[0]=test.opts[1]=0.5f;
            test.opts[2]=0.7f;
            test.anim[0]=second?0.8f:0.6f;
            test.anim[1]=second?0.6f:0.8f;
            test.anim[2]=second?-0.6f:0.8f;
            test.anim[3]=second?0.8f:0.6f;
            data=eyeData(test,e);
        }
#endif
        queue.WriteBuffer(r.uniform[e],0,&data,sizeof data);
    }
    if(s.targets[0]->image==s.targets[1]->image)return false;
#if !PRISM_DAWN_ENCODE
    auto enc=dev.CreateCommandEncoder();
    recordPasses(enc);
    auto cb=enc.Finish();
#endif
    bridge::current=&s;
    queue.Submit(1,&cb);
    wgpuInstanceProcessEvents(state->instance);
    bridge::current=nullptr;
    bool ok=!state->errors && !bridge::bad && !s.invalid && s.first==4 && s.resolved==2 && s.submissions==1;
    if(!ok || !(frames%180))
        LOG("DVK frame=%u source=%u eyes=%u submission=%u slot=%u/%u pass=%d bad=%d ok=%d",
            frames,s.first,s.resolved,s.submissions,indices[0],indices[1],!!bridge::accepted[0],bridge::bad,ok);
    ++frames;
#ifdef PRISM_DAWN_VERIFY
    if(ok)ok=bridge::verify(s,frames);
#endif
    return ok;
}

void shutdownImages(){
    auto d=bridge::binding.device;
    if(d && state && state->device){
        vkDeviceWaitIdle(d);
        for(auto& sets:bridge::eye)for(auto& out:sets){
            if(out.fb)vkDestroyFramebuffer(d,out.fb,nullptr);
            if(out.view)vkDestroyImageView(d,out.view,nullptr);
            out={};
        }
    }
    r={};
}
void shutdown(){
    if(state){state->stop();state.reset();}
    bridge::xr=XR_NULL_HANDLE;
    bridge::queue={};bridge::bad=false;bridge::sink={};
    bridge::original=nullptr;bridge::originalDevice=nullptr;bridge::createPass2KHR=nullptr;
    for(auto& pass:bridge::accepted)pass=VK_NULL_HANDLE;
    bridge::binding={XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
    frames=0;
}
} // namespace prism
