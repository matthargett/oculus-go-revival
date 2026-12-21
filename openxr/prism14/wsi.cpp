// SPDX-License-Identifier: GPL-3.0-only
// Present the last released images from the two independent XR swapchains
// directly from the application's Vulkan queue into Android's native window.
#include "vk.h"
#include "layers.h"
#include "audit.h"
#ifdef PACIFIC_WARP
#include "build/lens.h"
#include "retire.h"
#include "build/warp.h"
#include <string.h>
using optics::vert;
using optics::frag;
#else
#include "build/present.h"
#endif

namespace wsi {
namespace {
#define CHECK(expr) do { VkResult r_=(expr); if(r_!=VK_SUCCESS){ERR("%s: %d",#expr,r_); return false;} } while(0)
constexpr uint32_t MaxImages=8;
constexpr VkFormat EyeFormat=VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkImageSubresourceRange rg={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
constexpr VkImageLayout Color=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr VkImageLayout Read=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr uint64_t TimeoutNs=1500000000;
struct Frame {
    VkFence fence;
    VkCommandBuffer cmd;
    VkSemaphore available;
    VkDescriptorSet eye[2];
};
struct Device {
    VkDevice vk;
    VkQueue queue;
    uint32_t family;
    uint64_t cursor;
    VkCommandPool pool;
    VkSampler sampler;
    VkDescriptorSetLayout dsl;
    VkDescriptorPool descriptors;
    VkPipelineLayout layout;
    Frame frames[3];
#ifdef PACIFIC_WARP
    VkBuffer mesh;
    VkDeviceMemory memory;
#endif
} d;
struct Screen {
    VkSurfaceKHR surface;
    VkSwapchainKHR chain;
    VkExtent2D size;
    bool readback,bgra;
#ifdef PACIFIC_WARP
    bool available;
    uint32_t next;
#endif
    VkRenderPass pass;
    VkPipeline pipeline;
    VkShaderModule vs,fs;
    struct Target {
        VkImage image;
        VkImageView view;
        VkFramebuffer fb;
        VkSemaphore ready;
    } images[MaxImages];
} screen;
#include "capture-vk.h"
#ifdef PACIFIC_WARP
struct Params {float x,y,w,h; XrQuaternionf q; int turn; float gain;};
static_assert(sizeof(Params)==40,"warp shader ABI");
constexpr auto stage=VK_SHADER_STAGE_VERTEX_BIT;
bool uploadMesh() {
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size=sizeof(optics::mesh)+sizeof(optics::indices);
    ci.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    CHECK(vkCreateBuffer(d.vk,&ci,nullptr,&d.mesh));
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(d.vk,d.mesh,&req);
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(go_vk::physical,&mem);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize=req.size;
    constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    auto &m=ai.memoryTypeIndex;
    for(;m<mem.memoryTypeCount;++m) if((req.memoryTypeBits&(1u<<m)) &&
        (mem.memoryTypes[m].propertyFlags&flags)==flags)break;
    if(m==mem.memoryTypeCount)return false;
    CHECK(vkAllocateMemory(d.vk,&ai,nullptr,&d.memory));
    CHECK(vkBindBufferMemory(d.vk,d.mesh,d.memory,0));
    void *data=nullptr;
    CHECK(vkMapMemory(d.vk,d.memory,0,ci.size,0,&data));
    memcpy(data,optics::mesh,sizeof(optics::mesh));
    memcpy(static_cast<char*>(data)+sizeof(optics::mesh),optics::indices,sizeof(optics::indices));
    vkUnmapMemory(d.vk,d.memory);
    return true;
}
#else
struct Params {float x,y,w,h; int turn;};
constexpr auto stage=VK_SHADER_STAGE_FRAGMENT_BIT;
#endif
bool init() {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex=d.family;
    CHECK(vkCreateCommandPool(d.vk,&pool,nullptr,&d.pool));
    VkSamplerCreateInfo samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samp.magFilter=samp.minFilter=VK_FILTER_LINEAR;
    samp.addressModeU=samp.addressModeV=samp.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    CHECK(vkCreateSampler(d.vk,&samp,nullptr,&d.sampler));
    VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount=1; li.pBindings=&binding;
    CHECK(vkCreateDescriptorSetLayout(d.vk,&li,nullptr,&d.dsl));
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,6};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets=6; pi.poolSizeCount=1; pi.pPoolSizes=&size;
    CHECK(vkCreateDescriptorPool(d.vk,&pi,nullptr,&d.descriptors));
#ifdef PACIFIC_WARP
    if(!uploadMesh())return false;
#endif
    VkPushConstantRange push{stage,0,sizeof(Params)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=1;layout.pSetLayouts=&d.dsl;
    layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
    CHECK(vkCreatePipelineLayout(d.vk,&layout,nullptr,&d.layout));
    for(auto &f:d.frames) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=d.pool; ai.commandBufferCount=1;
        CHECK(vkAllocateCommandBuffers(d.vk,&ai,&f.cmd));
        VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        CHECK(vkCreateSemaphore(d.vk,&sem,nullptr,&f.available));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;
        CHECK(vkCreateFence(d.vk,&fi,nullptr,&f.fence));
        VkDescriptorSetLayout layouts[2]={d.dsl,d.dsl};
        VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ds.descriptorPool=d.descriptors;ds.descriptorSetCount=2;ds.pSetLayouts=layouts;
        CHECK(vkAllocateDescriptorSets(d.vk,&ds,f.eye));
    }
    return true;
}
bool pipeline(VkFormat format) {
    auto &s=screen;
    VkAttachmentDescription ad{};
    ad.format=format;ad.samples=VK_SAMPLE_COUNT_1_BIT;
    ad.loadOp=ad.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ad.storeOp=VK_ATTACHMENT_STORE_OP_STORE;ad.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ad.finalLayout=Color;
    VkAttachmentReference ref{0,Color};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
    VkSubpassDependency dep{};
    dep.srcSubpass=VK_SUBPASS_EXTERNAL;dep.dstSubpass=0;
    dep.srcStageMask=dep.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount=1;rp.pAttachments=&ad;
    rp.subpassCount=1;rp.pSubpasses=&sub;
    rp.dependencyCount=1;rp.pDependencies=&dep;
    CHECK(vkCreateRenderPass(d.vk,&rp,nullptr,&s.pass));
    VkShaderModuleCreateInfo sh{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    sh.codeSize=sizeof(vert);sh.pCode=vert;
    CHECK(vkCreateShaderModule(d.vk,&sh,nullptr,&s.vs));
    sh.codeSize=sizeof(frag);sh.pCode=frag;
    CHECK(vkCreateShaderModule(d.vk,&sh,nullptr,&s.fs));
    VkPipelineShaderStageCreateInfo stages[]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,s.vs,"main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,s.fs,"main"}};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
#ifdef PACIFIC_WARP
    VkVertexInputBindingDescription vb{0,sizeof(optics::Vertex),VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attr[4]{};
    for(uint32_t i=0;i<4;i++)attr[i]={i,0,VK_FORMAT_R32G32_SFLOAT,i*8};
    vin.vertexBindingDescriptionCount=1;vin.pVertexBindingDescriptions=&vb;
    vin.vertexAttributeDescriptionCount=4;vin.pVertexAttributeDescriptions=attr;
#endif
    VkPipelineInputAssemblyStateCreateInfo in{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    in.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount=vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth=1.f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState color{};
    color.colorWriteMask=15;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount=1;blend.pAttachments=&color;
    VkDynamicState states[]={VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_VIEWPORT};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount=2;dyn.pDynamicStates=states;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=2;gp.pStages=stages;
    gp.pVertexInputState=&vin;gp.pInputAssemblyState=&in;gp.pViewportState=&vp;
    gp.pRasterizationState=&rs;gp.pMultisampleState=&ms;gp.pColorBlendState=&blend;
    gp.pDynamicState=&dyn;gp.layout=d.layout;gp.renderPass=s.pass;
    CHECK(vkCreateGraphicsPipelines(d.vk,VK_NULL_HANDLE,1,&gp,nullptr,&s.pipeline));
    return true;
}
bool createView(VkImage image,VkFormat fmt,VkImageView *out,uint32_t slice=0,bool cube=false) {
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image=image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=fmt;view.subresourceRange=rg;view.subresourceRange.baseArrayLayer=slice;
    if(cube){view.viewType=VK_IMAGE_VIEW_TYPE_CUBE;view.subresourceRange.layerCount=6;}
    CHECK(vkCreateImageView(d.vk,&view,nullptr,out));
    return true;
}
bool attach(ANativeWindow *w) {
    auto &s=screen;
    VkAndroidSurfaceCreateInfoKHR a{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    a.window=w;
    CHECK(vkCreateAndroidSurfaceKHR(go_vk::instance,&a,nullptr,&s.surface));
    VkBool32 supported;
    CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(go_vk::physical,d.family,s.surface,&supported));
    VkSurfaceCapabilitiesKHR caps{};
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(go_vk::physical,s.surface,&caps));
    if(!supported || !(caps.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return false;
    VkSurfaceFormatKHR formats[32]{},chosen{};
    uint32_t n=32;
    CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(go_vk::physical,s.surface,&n,formats));
    for(uint32_t i=0;i<n;++i) {
        if(formats[i].colorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
        if(formats[i].format==EyeFormat) { chosen=formats[i]; break; }
        if(formats[i].format==VK_FORMAT_B8G8R8A8_UNORM) chosen=formats[i];
    }
    if(!chosen.format){ERR("No Android RGBA8 or BGRA8 UNORM surface");return false;}
    s.size=caps.currentExtent;
    if(s.size.width==UINT32_MAX) s.size={uint32_t(ANativeWindow_getWidth(w)),uint32_t(ANativeWindow_getHeight(w))};
    if(!s.size.width || !s.size.height) return false;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface=s.surface;
    ci.minImageCount=caps.minImageCount<3?3:caps.minImageCount;
    if(caps.maxImageCount && ci.minImageCount>caps.maxImageCount) ci.minImageCount=caps.maxImageCount;
    ci.imageFormat=chosen.format;ci.imageColorSpace=chosen.colorSpace;
    s.bgra=chosen.format==VK_FORMAT_B8G8R8A8_UNORM;
    ci.imageExtent=s.size;ci.imageArrayLayers=1;ci.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    s.readback=(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)!=0;
    if(s.readback)ci.imageUsage|=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if(!(caps.supportedTransforms&VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) return false;
    ci.preTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.compositeAlpha=(caps.supportedCompositeAlpha&VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)?
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR:VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode=VK_PRESENT_MODE_FIFO_KHR; ci.clipped=VK_TRUE;
#ifdef PACIFIC_WARP
    // A late frame supersedes a pending warp. Fall back to FIFO on drivers
    // that do not expose Android's asynchronous queue mode.
    uint32_t modes=16;
    VkPresentModeKHR list[16];
    if(vkGetPhysicalDeviceSurfacePresentModesKHR(go_vk::physical,s.surface,&modes,list)==VK_SUCCESS)
        for(uint32_t i=0;i<modes;++i)
            if(list[i]==VK_PRESENT_MODE_MAILBOX_KHR)ci.presentMode=list[i];
    LOG("XR_WSI mode=%s min=%u",ci.presentMode==VK_PRESENT_MODE_MAILBOX_KHR?"mailbox":"fifo",caps.minImageCount);
#endif
    CHECK(vkCreateSwapchainKHR(d.vk,&ci,nullptr,&s.chain));
    if(!pipeline(chosen.format))return false;
    n=MaxImages;
    VkImage images[MaxImages]{};
    CHECK(vkGetSwapchainImagesKHR(d.vk,s.chain,&n,images));
    for(uint32_t i=0;i<n;++i) {
        auto &t=s.images[i];
        t.image=images[i];
        if(!createView(images[i],chosen.format,&t.view))return false;
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass=s.pass;fb.attachmentCount=1;fb.pAttachments=&t.view;
        fb.width=s.size.width;fb.height=s.size.height;fb.layers=1;
        CHECK(vkCreateFramebuffer(d.vk,&fb,nullptr,&t.fb));
        VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        CHECK(vkCreateSemaphore(d.vk,&sem,nullptr,&t.ready));
    }
    LOG("Vulkan Android WSI %ux%u x%u fmt=%u transform=%u rotation=%d",s.size.width,s.size.height,n,chosen.format,caps.currentTransform,s.size.width<s.size.height?90:0);
    return true;
}
void change(VkCommandBuffer c,VkImage im,VkImageLayout from,VkImageLayout to,uint32_t layers=1) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout=from;b.newLayout=to;b.image=im;b.subresourceRange=rg;b.subresourceRange.layerCount=layers;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.srcAccessMask=from==Color?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:from==Read?VK_ACCESS_SHADER_READ_BIT:0;
    b.dstAccessMask=to==Color?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(c,from==Color?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:
        from==Read?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        to==Color?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,0,nullptr,0,nullptr,1,&b);
}
bool begin(Frame &f) {
    CHECK(vkWaitForFences(d.vk,1,&f.fence,VK_TRUE,TimeoutNs));
    CHECK(vkResetCommandBuffer(f.cmd,0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    CHECK(vkBeginCommandBuffer(f.cmd,&bi));
    return true;
}
bool submit(Frame &f,VkSemaphore ready) {
    CHECK(vkEndCommandBuffer(f.cmd));
    CHECK(vkResetFences(d.vk,1,&f.fence));
    VkPipelineStageFlags at=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&f.cmd;
    if(ready) {
        si.waitSemaphoreCount=si.signalSemaphoreCount=1;
        si.pWaitSemaphores=&f.available; si.pWaitDstStageMask=&at;
        si.pSignalSemaphores=&ready;
    }
#if PACIFIC_WARP_TICKETS
    if(ready)presentTimes.submit=hxp::nowNs();
#endif
    CHECK(vkQueueSubmit(d.queue,1,&si,f.fence));
    return true;
}
#if PACIFIC_ORDERED
#include "ordered-vk.h"
#endif
} // namespace

#if PACIFIC_ORDERED
bool composeOrdered(ANativeWindow *w,const HxComposeView *v,const PacificLayers &batch,uint64_t source) {
    return layered.draw(w,v,batch,source);
}
void resetOrdered() { layered.seen=0; }
#endif
bool bind(const XrGraphicsBindingVulkanKHR &b) {
    if(b.type!=XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR || !b.device || !b.instance || b.instance!=go_vk::instance ||
        b.physicalDevice!=go_vk::physical || d.vk) return false;
    d.vk=b.device;d.family=b.queueFamilyIndex;
    vkGetDeviceQueue(d.vk,d.family,b.queueIndex,&d.queue);
    if(!d.queue || !init()){stop();return false;}
    return true;
}
void detach() {
    auto &s=screen;
    if(!d.vk || !s.surface)return;
    vkDeviceWaitIdle(d.vk); // only while dismantling the Android surface
    for(auto &t:s.images) {
        vkDestroyFramebuffer(d.vk,t.fb,nullptr);
        vkDestroyImageView(d.vk,t.view,nullptr);
        vkDestroySemaphore(d.vk,t.ready,nullptr);
    }
    vkDestroyPipeline(d.vk,s.pipeline,nullptr);
    vkDestroyShaderModule(d.vk,s.vs,nullptr);
    vkDestroyShaderModule(d.vk,s.fs,nullptr);
    vkDestroyRenderPass(d.vk,s.pass,nullptr);
    vkDestroySwapchainKHR(d.vk,s.chain,nullptr);
    vkDestroySurfaceKHR(go_vk::instance,s.surface,nullptr);
    s={};
}
void stop() {
    if(!d.vk)return;
    detach();
#if PACIFIC_ORDERED
    layered.stop();
#endif
    capture.release();
    for(auto &f:d.frames) {
        vkDestroyFence(d.vk,f.fence,nullptr);
        vkDestroySemaphore(d.vk,f.available,nullptr);
    }
#ifdef PACIFIC_WARP
    vkDestroyBuffer(d.vk,d.mesh,nullptr);
    vkFreeMemory(d.vk,d.memory,nullptr);
#endif
    vkDestroyDescriptorPool(d.vk,d.descriptors,nullptr);
    vkDestroyPipelineLayout(d.vk,d.layout,nullptr);
    vkDestroyDescriptorSetLayout(d.vk,d.dsl,nullptr);
    vkDestroySampler(d.vk,d.sampler,nullptr);
    vkDestroyCommandPool(d.vk,d.pool,nullptr);
    d={};
}
bool images(HxSwapchainGfx *sc,XrSwapchainUsageFlags usage) {
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(go_vk::physical,&mem);
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    if(usage & XR_SWAPCHAIN_USAGE_MUTABLE_FORMAT_BIT)ci.flags|=VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    ci.imageType=VK_IMAGE_TYPE_2D;ci.format=EyeFormat;
    ci.extent={uint32_t(sc->width),uint32_t(sc->height),1};
    ci.mipLevels=1;ci.arrayLayers=sc->arraySize?sc->layerCount():1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
    if(sc->cube)ci.flags|=VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    for(int i=0;i<EyeBuffers;++i) {
        CHECK(vkCreateImage(d.vk,&ci,nullptr,&sc->images[i]));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(d.vk,sc->images[i],&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        auto &m=ai.memoryTypeIndex;
        for(;m<mem.memoryTypeCount;++m) if((req.memoryTypeBits&(1u<<m)) &&
            (mem.memoryTypes[m].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))break;
        if(m==mem.memoryTypeCount)return false;
        CHECK(vkAllocateMemory(d.vk,&ai,nullptr,&sc->memory[i]));
        CHECK(vkBindImageMemory(d.vk,sc->images[i],sc->memory[i],0));
        if(!createView(sc->images[i],EyeFormat,&sc->views[i],0,sc->cube))return false;
        if(sc->arraySize==2 && !createView(sc->images[i],EyeFormat,&sc->second[i],1))return false;
    }
    auto &f=d.frames[d.cursor%3];
    if(!begin(f))return false;
    for(auto im:sc->images)change(f.cmd,im,VK_IMAGE_LAYOUT_UNDEFINED,Color,ci.arrayLayers);
    if(!submit(f,VK_NULL_HANDLE))return false;
    CHECK(vkWaitForFences(d.vk,1,&f.fence,VK_TRUE,TimeoutNs));
    return true;
}
void destroyImages(HxSwapchainGfx *sc) {
    vkDeviceWaitIdle(d.vk); // application and compositor own views until now
    for(int i=0;i<EyeBuffers;++i) {
        vkDestroyImageView(d.vk,sc->views[i],nullptr);
        vkDestroyImageView(d.vk,sc->second[i],nullptr);
        vkDestroyImage(d.vk,sc->images[i],nullptr);
        vkFreeMemory(d.vk,sc->memory[i],nullptr);
    }
}
bool acquire(HxSwapchainGfx *sc,uint32_t i) {
#ifdef PACIFIC_WARP
    if(sc->owner[i] && warp::retired(d.cursor,sc->serial[i],sizeof(d.frames)/sizeof(*d.frames)))
        sc->owner[i]=VK_NULL_HANDLE;
#endif
    if(sc->owner[i]) CHECK(vkWaitForFences(d.vk,1,&sc->owner[i],VK_TRUE,TimeoutNs));
    sc->owner[i]=VK_NULL_HANDLE;
    return true;
}
#ifdef PACIFIC_WARP
// Called only by the presentation worker. Do not touch the application
// queue, a submitted descriptor set, or a producer's eye-image state here.
bool dequeue(ANativeWindow *w) {
    auto &s=screen;
    if(s.available)return true;
    if(!s.chain && !attach(w))return false;
    auto &f=d.frames[d.cursor%3];
    CHECK(vkWaitForFences(d.vk,1,&f.fence,VK_TRUE,TimeoutNs));
    VkResult r=vkAcquireNextImageKHR(d.vk,s.chain,TimeoutNs,f.available,VK_NULL_HANDLE,&s.next);
    if(r==VK_ERROR_OUT_OF_DATE_KHR)return true; // rebuild while holding the queue
    if(r!=VK_SUCCESS && r!=VK_SUBOPTIMAL_KHR){ERR("XR dequeue %d",r);return false;}
    s.available=true;
    return true;
}
#endif
bool compose(ANativeWindow *w,const HxComposeView *v) {
    auto &s=screen;
    auto &f=d.frames[d.cursor%3];
    if(!s.chain && !attach(w))return false;
    if(!begin(f))return false;
    uint32_t index=0;
#ifdef PACIFIC_WARP
    if(s.available) {
        index=s.next;
        s.available=false;
    } else
#endif
    {
        VkResult a=vkAcquireNextImageKHR(d.vk,s.chain,TimeoutNs,f.available,VK_NULL_HANDLE,&index);
        if(a==VK_ERROR_OUT_OF_DATE_KHR) {
            detach();
            if(!attach(w))return false;
            a=vkAcquireNextImageKHR(d.vk,s.chain,TimeoutNs,f.available,VK_NULL_HANDLE,&index);
        }
        if(a!=VK_SUCCESS && a!=VK_SUBOPTIMAL_KHR){ERR("vkAcquireNextImageKHR %d",a);return false;}
    }
    auto &target=s.images[index];
    auto cmd=f.cmd;
    VkImage eye[2]{};
    for(int e=0;e<2;++e) {
        auto *sc=v[e].swapchain;
        uint32_t i=v[e].imageIndex;
        eye[e]=sc->images[i];
        VkDescriptorImageInfo image{d.sampler,sc->views[i],Read};
        VkWriteDescriptorSet ds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        ds.dstSet=f.eye[e];ds.descriptorCount=1;
        ds.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;ds.pImageInfo=&image;
        vkUpdateDescriptorSets(d.vk,1,&ds,0,nullptr);
        if(!e || eye[0]!=eye[1])change(cmd,eye[e],Color,Read);
    }
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass=s.pass;pass.framebuffer=target.fb;pass.renderArea.extent=s.size;
    vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.pipeline);
    int width=s.size.width,height=s.size.height;
    bool portrait=width<height;
#ifdef PACIFIC_WARP
    warp::late(v);
    vkCmdBindIndexBuffer(cmd,d.mesh,sizeof(optics::mesh),VK_INDEX_TYPE_UINT16);
#endif
    for(int e=0;e<2;++e) {
        auto &r=v[e].rect;
        auto *sc=v[e].swapchain;
        Params p{float(r.offset.x)/sc->width,float(r.offset.y)/sc->height,
                 float(r.extent.width)/sc->width,float(r.extent.height)/sc->height,
#ifdef PACIFIC_WARP
                 warp::rotation(e),
#endif
                 portrait?1:0
#ifdef PACIFIC_WARP
                 ,warp::gain()
#endif
                 };
        int x=portrait?0:e*width/2, y=portrait?e*height/2:0;
        uint32_t ew=portrait?width:(e?width-width/2:width/2),eh=portrait?(e?height-height/2:height/2):height;
        VkViewport vp{float(x),float(y),float(ew),float(eh),0,1};
        VkRect2D rect{{x,y},{ew,eh}};
        vkCmdSetViewport(cmd,0,1,&vp);vkCmdSetScissor(cmd,0,1,&rect);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,d.layout,0,1,&f.eye[e],0,nullptr);
        vkCmdPushConstants(cmd,d.layout,stage,0,sizeof(p),&p);
#ifdef PACIFIC_WARP
        VkDeviceSize offset=e*sizeof(optics::mesh[0]);
        vkCmdBindVertexBuffers(cmd,0,1,&d.mesh,&offset);
        vkCmdDrawIndexed(cmd,6144,1,0,0,0);
#else
        vkCmdDraw(cmd,3,1,0,0);
#endif
    }
    vkCmdEndRenderPass(cmd);
#if defined(PACIFIC_WARP) && !defined(PACIFIC_WARP_AUDIT)
    bool inspect=false;
#else
    bool inspect=!d.cursor && eye[0]!=eye[1] && capture.allocate(v);
#endif
    if(inspect)capture.record(cmd,eye,target.image);
    else {
#if !defined(PACIFIC_WARP) || defined(PACIFIC_WARP_AUDIT)
        if(!d.cursor) {
            ERR("XR_RGB skipped window=%ux%u WSI transfer=%d",s.size.width,s.size.height,s.readback);
            capture.release();
        }
#endif
        for(int e=0;e<2;++e) if(!e || eye[0]!=eye[1])change(cmd,eye[e],Read,Color);
        Capture::barrier(cmd,target.image,Color,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    if(!submit(f,target.ready))return false;
    for(int e=0;e<2;++e) {
        v[e].swapchain->owner[v[e].imageIndex]=f.fence;
#ifdef PACIFIC_WARP
        v[e].swapchain->serial[v[e].imageIndex]=d.cursor+1;
#endif
    }
    ++d.cursor;
    // Present semaphores are reused by acquired image, never by frame number.
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount=1;pi.pWaitSemaphores=&target.ready;
    pi.swapchainCount=1;pi.pSwapchains=&s.chain;pi.pImageIndices=&index;
#if PACIFIC_WARP_TICKETS
    presentTimes.enter=hxp::nowNs();
#endif
    VkResult result=vkQueuePresentKHR(d.queue,&pi);
#if PACIFIC_WARP_TICKETS
    presentTimes.returned=hxp::nowNs();
#endif
    if(inspect && !capture.read(f.fence)) ERR("XR_RGB Vulkan readback failed");
    if(result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR){ERR("vkQueuePresentKHR %d",result);return false;}
    return true;
}
} // namespace wsi
