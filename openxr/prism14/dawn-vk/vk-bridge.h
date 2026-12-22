// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Only linked into the experimental Prism Vulkan client. Dawn's native
// proc resolver is private to this DSO. No system table is changed.
#include <cstring>
#ifdef PRISM_DAWN_EXTREMA
#include "extrema.h"
#endif
#include <type_traits>
#include <dlfcn.h>

namespace prism::bridge {
static XrInstance xr;
static XrSystemId systemId;
static XrGraphicsBindingVulkanKHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
static PFN_xrCreateVulkanInstanceKHR createInstance;
static PFN_xrGetVulkanGraphicsDevice2KHR getPhysical;
static PFN_xrCreateVulkanDeviceKHR createDevice;
static PFN_vkGetInstanceProcAddr original;
static PFN_vkGetDeviceProcAddr originalDevice;
static VkQueue queue;
static constexpr VkImageLayout Color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
struct Eye {
    VkImage image;
    VkImageView view;
    VkFramebuffer fb;
    VkRenderPass pass;
};
static Eye eye[2][count];
static unsigned available[2];
struct Submission {
    Eye* targets[2];
    unsigned first=0, resolved=0, submissions=0;
    VkCommandBuffer cmd{};
    bool invalid=false;
};
static thread_local Submission* current;

// The first four WebGPU render passes are the stereo scene and GI arrays.
// The last two use the same write-only texture with whole-area Clear/Store.
// For those passes only, bind the acquired XR framebuffer at record time.
// Both framebuffers were created for the exact same VkRenderPass. Never
// patch, steal or free Dawn-managed memory or XR-owned VkImages.
static VkRenderPass accepted[16];
static VkFramebuffer sink;
static bool bad;
static PFN_vkCreateRenderPass2KHR createPass2KHR;
template<class Info>
static void remember(const Info* info,VkRenderPass pass) {
    if(info->attachmentCount!=1 || info->subpassCount!=1 || info->flags || info->pNext)return;
    if constexpr(std::is_same_v<Info,VkRenderPassCreateInfo2KHR>) {
        if(info->pSubpasses[0].viewMask!=0 || info->pSubpasses[0].pNext)return;
    }
    const auto& a=info->pAttachments[0];
    const auto& s=info->pSubpasses[0];
    if(a.flags || a.format!=VK_FORMAT_R8G8B8A8_UNORM || a.samples!=VK_SAMPLE_COUNT_1_BIT ||
       a.loadOp!=VK_ATTACHMENT_LOAD_OP_CLEAR || a.storeOp!=VK_ATTACHMENT_STORE_OP_STORE ||
       a.initialLayout!=Color || a.finalLayout!=Color ||
       s.colorAttachmentCount!=1 || !s.pColorAttachments ||
       s.pColorAttachments[0].attachment!=0 || s.pColorAttachments[0].layout!=Color ||
       s.inputAttachmentCount || s.pDepthStencilAttachment || s.pResolveAttachments ||
       s.pipelineBindPoint!=VK_PIPELINE_BIND_POINT_GRAPHICS)return;
    for(auto& slot:accepted)if(!slot){slot=pass;return;}
    bad=true;
}
static VkResult VKAPI_CALL renderPass(VkDevice d,const VkRenderPassCreateInfo* info,
                                    const VkAllocationCallbacks* a,VkRenderPass* out) {
    auto r=vkCreateRenderPass(d,info,a,out);
    if(r==VK_SUCCESS)remember(info,*out);
    return r;
}
static VkResult VKAPI_CALL renderPass2(VkDevice d,const VkRenderPassCreateInfo2KHR* info,
                                     const VkAllocationCallbacks* a,VkRenderPass* out) {
    auto r=createPass2KHR(d,info,a,out);
    if(r==VK_SUCCESS)remember(info,*out);
    return r;
}
static void VKAPI_CALL destroyPass(VkDevice d,VkRenderPass p,const VkAllocationCallbacks* a) {
    for(auto& sets:eye)for(auto& e:sets)if(e.fb && e.pass==p)bad=true;
    for(auto& slot:accepted)if(slot==p)slot=VK_NULL_HANDLE;
    vkDestroyRenderPass(d,p,a);
}
static VkResult VKAPI_CALL framebuffer(VkDevice d,const VkFramebufferCreateInfo* info,
                                        const VkAllocationCallbacks* a,VkFramebuffer* out) {
    auto r=vkCreateFramebuffer(d,info,a,out);
    if(r==VK_SUCCESS && d==binding.device && info->width==unsigned(width) && info->height==unsigned(height)) {
        if(sink || info->flags || info->pNext || info->attachmentCount!=1 ||
           info->layers!=1 || !info->pAttachments)bad=true;
        else sink=*out;
        LOG("DVK full framebuffer %ux%u n=%u valid=%d",info->width,info->height,info->attachmentCount,!bad);
    }
    return r;
}
static void VKAPI_CALL destroyFb(VkDevice d,VkFramebuffer f,const VkAllocationCallbacks* a) {
    if(sink==f)sink=VK_NULL_HANDLE;
    vkDestroyFramebuffer(d,f,a);
}
static bool valid(const VkRenderPassBeginInfo& info,Eye& e) {
    bool known=false;
    for(auto p:accepted)if(p && p==info.renderPass)known=true;
    if(!known || !e.view || !e.image || info.pNext || info.clearValueCount!=1 ||
       info.renderArea.offset.x || info.renderArea.offset.y ||
       info.renderArea.extent.width!=unsigned(width) || info.renderArea.extent.height!=unsigned(height))return false;
    if(!e.fb) {
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass=info.renderPass;
        ci.attachmentCount=1;
        ci.pAttachments=&e.view;ci.width=width;ci.height=height;ci.layers=1;
        if(vkCreateFramebuffer(binding.device,&ci,nullptr,&e.fb)!=VK_SUCCESS)return false;
        e.pass=info.renderPass;
    }
    return e.pass==info.renderPass;
}
static void VKAPI_CALL begin(VkCommandBuffer cmd,const VkRenderPassBeginInfo* info,VkSubpassContents c) {
    auto* s=current;
    if(!s) {vkCmdBeginRenderPass(cmd,info,c);return;}
    auto p=*info;
    if(p.framebuffer==sink && sink) {
        if(!bad && !s->invalid && s->first==4 && s->resolved<2 && (!s->cmd || s->cmd==cmd) &&
           c==VK_SUBPASS_CONTENTS_INLINE &&
           valid(p,*s->targets[s->resolved])) {
            auto& e=*s->targets[s->resolved++];
            p.framebuffer=e.fb;
            s->cmd=cmd;
            // The runtime's acquire wait has retired prior uses. Its image
            // starts in COLOR and the checked render pass ends in COLOR.
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.oldLayout=b.newLayout=Color;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.image=e.image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&b);
        } else s->invalid=true;
    } else {
        ++s->first;
        if(p.renderArea.extent.width!=unsigned(inner) || p.renderArea.extent.height!=unsigned(innerHeight))
            s->invalid=true;
    }
    vkCmdBeginRenderPass(cmd,&p,c);
}
static VkResult VKAPI_CALL submit(VkQueue q,uint32_t n,const VkSubmitInfo* infos,VkFence fence) {
    auto r=vkQueueSubmit(q,n,infos,fence);
    auto* s=current;
    if(s && r==VK_SUCCESS && q==queue && s->cmd) {
        for(uint32_t i=0;i<n;++i)
            for(uint32_t k=0;k<infos[i].commandBufferCount;++k)
                if(infos[i].pCommandBuffers[k]==s->cmd)++s->submissions;
    }
    return r;
}
static VkResult VKAPI_CALL instance(const VkInstanceCreateInfo* ci,const VkAllocationCallbacks* a,VkInstance* out) {
    if(binding.instance || !original)return VK_ERROR_INITIALIZATION_FAILED;
    XrVulkanInstanceCreateInfoKHR info{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    info.systemId=systemId;info.pfnGetInstanceProcAddr=original;
    info.vulkanCreateInfo=ci;info.vulkanAllocator=a;
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    XrResult x=createInstance(xr,&info,out,&r);
    LOG("DVK instance xr=%d vk=%d",x,r);
    if(XR_FAILED(x))return VK_ERROR_INITIALIZATION_FAILED;
    if(r==VK_SUCCESS)binding.instance=*out;
    return r;
}
static VkResult VKAPI_CALL device(VkPhysicalDevice p,const VkDeviceCreateInfo* ci,
                                 const VkAllocationCallbacks* a,VkDevice* out) {
    if(!binding.instance || binding.device || ci->queueCreateInfoCount!=1 ||
       ci->pQueueCreateInfos[0].queueCount!=1)return VK_ERROR_INITIALIZATION_FAILED;
    XrVulkanGraphicsDeviceGetInfoKHR gpu{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    gpu.systemId=systemId;gpu.vulkanInstance=binding.instance;
    auto x=getPhysical(xr,&gpu,&binding.physicalDevice);
    if(XR_FAILED(x) || p!=binding.physicalDevice)return VK_ERROR_INITIALIZATION_FAILED;
    XrVulkanDeviceCreateInfoKHR info{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    info.systemId=systemId;info.pfnGetInstanceProcAddr=original;
    info.vulkanPhysicalDevice=p;info.vulkanCreateInfo=ci;info.vulkanAllocator=a;
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    x=createDevice(xr,&info,out,&r);
    LOG("DVK device xr=%d vk=%d queueFamily=%u",x,r,ci->pQueueCreateInfos[0].queueFamilyIndex);
    if(XR_FAILED(x))return VK_ERROR_INITIALIZATION_FAILED;
    if(r==VK_SUCCESS) {
        binding.device=*out;
        binding.queueFamilyIndex=ci->pQueueCreateInfos[0].queueFamilyIndex;
        vkGetDeviceQueue(*out,binding.queueFamilyIndex,0,&queue);
    }
    return r;
}
#ifdef PRISM_DAWN_EXTREMA
static VkResult VKAPI_CALL shaderModule(VkDevice d,const VkShaderModuleCreateInfo *info,
                                        const VkAllocationCallbacks *a,VkShaderModule *out){
    auto fn=reinterpret_cast<PFN_vkCreateShaderModule>(originalDevice(d,"vkCreateShaderModule"));
    if(!fn)return VK_ERROR_INITIALIZATION_FAILED;
    extrema::Edit edit;
    if(info && !info->pNext && !(info->codeSize%4) &&
       edit.prepare(info->pCode,info->codeSize/4)){
        auto copy=*info;
        copy.pCode=edit.words.data();
        LOG("DVK extrema bytes=%zu min=%u max=%u clamp=%u",info->codeSize,
            edit.mins,edit.maxes,edit.clamps);
        return fn(d,&copy,a,out);
    }
    return fn(d,info,a,out);
}
#endif
static PFN_vkVoidFunction VKAPI_CALL resolveDevice(VkDevice d,const char* name) {
    auto p=originalDevice(d,name);
    if(!p || d!=binding.device)return p;
#define PROC(api,call) if(!strcmp(name,"vk" #api))return (PFN_vkVoidFunction)call
#ifdef PRISM_DAWN_EXTREMA
    PROC(CreateShaderModule,shaderModule);
#endif
    PROC(CreateRenderPass,renderPass);
    if(!strcmp(name,"vkCreateRenderPass2KHR") || !strcmp(name,"vkCreateRenderPass2")) {
        createPass2KHR=(PFN_vkCreateRenderPass2KHR)p;
        return (PFN_vkVoidFunction)renderPass2;
    }
    PROC(DestroyRenderPass,destroyPass);
    PROC(CreateFramebuffer,framebuffer);
    PROC(DestroyFramebuffer,destroyFb);
    PROC(CmdBeginRenderPass,begin);
    PROC(QueueSubmit,submit);
    return p;
}
static PFN_vkVoidFunction VKAPI_CALL resolve(VkInstance inst,const char* name) {
    auto p=original(inst,name);
    if(!p)return p;
    PROC(CreateInstance,instance);
    PROC(CreateDevice,device);
    if(!strcmp(name,"vkGetDeviceProcAddr")){
        originalDevice=(PFN_vkGetDeviceProcAddr)p;
        return (PFN_vkVoidFunction)resolveDevice;
    }
    return p;
#undef PROC
}
} // namespace prism::bridge

extern "C" void* __real_dlsym(void*,const char*);
extern "C" __attribute__((visibility("hidden"))) void* __wrap_dlsym(void* lib,const char* name) {
    void* p=__real_dlsym(lib,name);
    if(p && !strcmp(name,"vkGetInstanceProcAddr") && prism::bridge::xr) {
        prism::bridge::original=(PFN_vkGetInstanceProcAddr)p;
        return (void*)prism::bridge::resolve;
    }
    return p;
}
