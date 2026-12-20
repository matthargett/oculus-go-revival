// SPDX-License-Identifier: GPL-3.0-only
// This host test uses SDK types and synthetic handles, with no Vulkan loader.
#include <cassert>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr_platform.h>
namespace prism {
struct Frame {float tan[2][4],opts[4];};
constexpr unsigned count=3;
constexpr int width=1280,height=1440,inner=640,innerHeight=720;
}
#define LOG(...) ((void)0)
#include "vk-bridge.h"
using namespace prism::bridge;
template<class T> static T handle(uintptr_t n) {return reinterpret_cast<T>(n);}
static VkDevice deviceId=handle<VkDevice>(1);
static VkRenderPass passId=handle<VkRenderPass>(2);
static VkCommandBuffer cmd=handle<VkCommandBuffer>(3);
static VkFramebuffer seen[20];
static VkImage transitions[20];
static unsigned calls, barriers;
static bool fail;
extern "C" void* __real_dlsym(void*,const char*){return nullptr;}
VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue(VkDevice,uint32_t,uint32_t,VkQueue*){}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateRenderPass(VkDevice,const VkRenderPassCreateInfo*,
        const VkAllocationCallbacks*,VkRenderPass* out){*out=passId;return VK_SUCCESS;}
VKAPI_ATTR void VKAPI_CALL vkDestroyRenderPass(VkDevice,VkRenderPass,const VkAllocationCallbacks*){}
VKAPI_ATTR void VKAPI_CALL vkDestroyFramebuffer(VkDevice,VkFramebuffer,const VkAllocationCallbacks*){}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateFramebuffer(VkDevice d,const VkFramebufferCreateInfo* p,
        const VkAllocationCallbacks*,VkFramebuffer* out){
    assert(d==deviceId && p->renderPass==passId && p->width==1280 && p->height==1440 && p->layers==1);
    if(fail)return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out=handle<VkFramebuffer>(reinterpret_cast<uintptr_t>(p->pAttachments[0])+100);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkCmdBeginRenderPass(VkCommandBuffer b,const VkRenderPassBeginInfo* p,
        VkSubpassContents){assert(b==cmd);seen[calls++]=p->framebuffer;}
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue,uint32_t,const VkSubmitInfo*,VkFence){
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier(VkCommandBuffer b,VkPipelineStageFlags src,
        VkPipelineStageFlags dst,VkDependencyFlags,uint32_t,const VkMemoryBarrier*,
        uint32_t,const VkBufferMemoryBarrier*,uint32_t n,const VkImageMemoryBarrier* im){
    assert(b==cmd && n==1 && im->oldLayout==Color && im->newLayout==Color);
    assert(src==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT && dst==VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    assert(im->srcQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED && im->dstQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED);
    transitions[barriers++]=im->image;
}
#define ERR(...) ((void)0)
#include "held.h"
#include "frame.h"
static XrSwapchain eyes[]={handle<XrSwapchain>(21),handle<XrSwapchain>(22)};
static XrResult acquireRC,waitRC,releaseRC;
static uint32_t slot;
static unsigned released;
XRAPI_ATTR XrResult XRAPI_CALL xrAcquireSwapchainImage(XrSwapchain sc,
    const XrSwapchainImageAcquireInfo*,uint32_t* i){
    *i=slot;
    return sc==eyes[1]?acquireRC:XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL xrWaitSwapchainImage(XrSwapchain sc,
    const XrSwapchainImageWaitInfo* info){
    assert(info->timeout==XR_INFINITE_DURATION);
    return sc==eyes[1]?waitRC:XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL xrReleaseSwapchainImage(XrSwapchain sc,
    const XrSwapchainImageReleaseInfo*){
    assert(released<2 && sc==eyes[released++]);
    return sc==eyes[0]?releaseRC:XR_SUCCESS;
}
static void testPair(){
    {prism::EyePair p(eyes);assert(p.next() && p.next() && !p.next() && p.release());}
    assert(released==2);
    released=0;acquireRC=XR_ERROR_RUNTIME_FAILURE;
    {prism::EyePair p(eyes);assert(p.next() && !p.next());}
    assert(released==1);
    released=0;acquireRC=XR_SUCCESS;waitRC=XR_TIMEOUT_EXPIRED;
    {prism::EyePair p(eyes);assert(p.next() && !p.next());}
    assert(released==1);
    released=0;waitRC=XR_SUCCESS;slot=prism::count;
    {prism::EyePair p(eyes);assert(!p.next());}
    assert(released==1);
    released=0;slot=1;releaseRC=XR_ERROR_RUNTIME_FAILURE;
    {prism::EyePair p(eyes);assert(p.next() && p.next() && !p.release());}
    assert(released==2);
    released=0;releaseRC=XR_SUCCESS;
    {prism::EyePair p(eyes);assert(p.next() && p.next());}
    assert(released==2); // draw failed before explicit release
}
int main(){
    testPair();
    prism::Frame frame{{{-1,.9f,-.8f,.7f},{-.9f,1,-.65f,.75f}},{1,1,1,0}};
    for(unsigned e=0;e<2;++e){
        auto d=prism::eyeData(frame,e);
        assert(d.opts[3]==float(e));
        assert(d.tan[e][0]==frame.tan[e][0] && d.tan[e][1]==frame.tan[e][1]);
        assert(d.tan[e][2]==frame.tan[e][3] && d.tan[e][3]==frame.tan[e][2]);
        for(unsigned row=0;row<=1440;++row){
            float t=float(row)/1440;
            float wgsl=(1-t)*d.tan[e][2]+t*d.tan[e][3];
            float glsl=t*frame.tan[e][2]+(1-t)*frame.tan[e][3];
            assert(wgsl==glsl);
        }
    }
    binding.device=deviceId;
    queue=handle<VkQueue>(4);
    VkAttachmentDescription attachment{};
    attachment.format=VK_FORMAT_R8G8B8A8_UNORM;
    attachment.samples=VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    attachment.initialLayout=Color;
    attachment.finalLayout=VK_IMAGE_LAYOUT_GENERAL;
    VkAttachmentReference reference{0,Color};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;
    sub.pColorAttachments=&reference;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount=ci.subpassCount=1;
    ci.pAttachments=&attachment;ci.pSubpasses=&sub;
    remember(&ci,passId);
    assert(!accepted[0]);
    attachment.finalLayout=Color;
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
    remember(&ci,passId);
    assert(!accepted[0]);
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
    ci.pNext=&ci;
    remember(&ci,passId);
    assert(!accepted[0]);
    ci.pNext=nullptr;
    remember(&ci,passId);
    assert(accepted[0]==passId);
    VkAttachmentDescription2KHR a2{VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2_KHR};
    a2.format=attachment.format;a2.samples=attachment.samples;
    a2.loadOp=attachment.loadOp;a2.storeOp=attachment.storeOp;
    a2.initialLayout=a2.finalLayout=Color;
    VkAttachmentReference2KHR r2{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2_KHR};
    r2.layout=Color;r2.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    VkSubpassDescription2KHR s2{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2_KHR};
    s2.colorAttachmentCount=1;s2.pColorAttachments=&r2;
    VkRenderPassCreateInfo2KHR c2{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2_KHR};
    c2.attachmentCount=c2.subpassCount=1;
    c2.pAttachments=&a2;c2.pSubpasses=&s2;
    auto p2=handle<VkRenderPass>(12);
    s2.viewMask=1;
    remember(&c2,p2);
    assert(!accepted[1]);
    s2.viewMask=0;
    remember(&c2,p2);
    assert(accepted[1]==p2);
    destroyPass(deviceId,p2,nullptr);
    assert(!accepted[1] && !bad);
    VkImageView scratch=handle<VkImageView>(5);
    VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    f.attachmentCount=1;f.pAttachments=&scratch;
    f.width=1280;f.height=1440;f.layers=1;f.renderPass=passId;
    VkFramebuffer fb{};
    assert(framebuffer(deviceId,&f,nullptr,&fb)==VK_SUCCESS && fb==sink && !bad);
    VkRenderPassBeginInfo p{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    p.renderPass=passId;p.clearValueCount=1;
    p.framebuffer=sink;p.renderArea.extent={1280,1440};
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(seen[0]==sink && !barriers);
    Eye left{handle<VkImage>(6),handle<VkImageView>(7)};
    Eye right{handle<VkImage>(8),handle<VkImageView>(9)};
    Submission s{{&left,&right}};
    current=&s;
    auto source=p;
    source.framebuffer=handle<VkFramebuffer>(10);
    source.renderArea.extent={640,720};
    for(int i=0;i<4;++i)begin(cmd,&source,VK_SUBPASS_CONTENTS_INLINE);
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.first==4 && s.resolved==2 && !s.invalid && barriers==2);
    assert(seen[5]!=seen[6] && seen[5]==left.fb && seen[6]==right.fb);
    assert(transitions[0]==left.image && transitions[1]==right.image);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount=1;si.pCommandBuffers=&cmd;
    submit(handle<VkQueue>(13),1,&si,{});
    assert(s.submissions==0);
    submit(queue,1,&si,{});
    assert(s.submissions==1);
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[7]==sink && barriers==2);
    s=Submission{{&left,&right}};
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[8]==sink);
    s=Submission{{&left,&right}};
    s.first=4;
    p.renderArea.extent.width=100;
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[9]==sink);
    s=Submission{{&left,&right}};
    s.first=4;
    p.renderArea.extent.width=1280;
    left.fb={};fail=true;
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[10]==sink && barriers==2);
    s=Submission{{&left,&right}};
    s.first=4;
    s.cmd=handle<VkCommandBuffer>(14);
    fail=false;
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[11]==sink && barriers==2);
    s=Submission{{&left,&right}};
    s.first=4;
    p.renderPass=p2;
    begin(cmd,&p,VK_SUBPASS_CONTENTS_INLINE);
    assert(s.invalid && seen[12]==sink && barriers==2);
    destroyFb(deviceId,sink,nullptr);
    destroyPass(deviceId,passId,nullptr);
    assert(!sink && !accepted[0]);
    puts("PASS checked pass layouts, subpass order, eye views, barriers, queue and failure cases");
}
