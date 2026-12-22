// SPDX-License-Identifier: GPL-2.0-only
// Single-process, private render targets for the unmodified Prism Vulkan APK.
// This test supplies only the functions used by the renderer. No XR session.
#define PRISM_VK 1
#include "prism.h"
#include "preview.h"
#ifdef PRISM_MOTION
#include "motion.h"
#endif
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <math.h>

#define MUST(expr) do { if (!(expr)) {fprintf(stderr,"failed line %d: %s\n",__LINE__,#expr);exit(2);} } while (0)
#define VK(expr) do {VkResult r=(expr);if (r!=VK_SUCCESS){fprintf(stderr,"Vulkan line %d result %d\n",__LINE__,r);exit(3);}}while(0)
namespace {
using namespace prism;
using namespace prism::full;
struct Eye {
    VkImage image[count];
    VkDeviceMemory memory[count];
} targets[2];
constexpr VkDeviceSize eyeBytes=VkDeviceSize(N)*4;
int context;
const auto instance=reinterpret_cast<XrInstance>(&context);

XrResult requirements(XrInstance,XrSystemId,XrGraphicsRequirementsVulkanKHR *req) {
    req->minApiVersionSupported=req->maxApiVersionSupported=XR_MAKE_VERSION(1,1,0);
    return XR_SUCCESS;
}
XrResult createInstance(XrInstance,const XrVulkanInstanceCreateInfoKHR *i,VkInstance *out,VkResult *r) {
    *r=vkCreateInstance(i->vulkanCreateInfo,i->vulkanAllocator,out);
    return XR_SUCCESS;
}
XrResult physical(XrInstance,const XrVulkanGraphicsDeviceGetInfoKHR *i,VkPhysicalDevice *gpu) {
    auto enumerate=(PFN_vkEnumeratePhysicalDevices)vkGetInstanceProcAddr(i->vulkanInstance,"vkEnumeratePhysicalDevices");
    uint32_t n=1;
    return enumerate && enumerate(i->vulkanInstance,&n,gpu)==VK_SUCCESS && n==1 ?
        XR_SUCCESS : XR_ERROR_GRAPHICS_DEVICE_INVALID;
}
XrResult createDevice(XrInstance,const XrVulkanDeviceCreateInfoKHR *i,VkDevice *out,VkResult *r) {
    *r=vkCreateDevice(i->vulkanPhysicalDevice,i->vulkanCreateInfo,i->vulkanAllocator,out);
    return XR_SUCCESS;
}
} // namespace

extern "C" XrResult xrGetInstanceProcAddr(XrInstance x,const char* name,PFN_xrVoidFunction *p) {
    if (x!=instance || !name || !p) return XR_ERROR_VALIDATION_FAILURE;
#define EXPORT(entry,fn) if(!strcmp(name,"xr" #entry)) {PFN_xr##entry f=fn; *p=(PFN_xrVoidFunction)f; return XR_SUCCESS;}
    EXPORT(GetVulkanGraphicsRequirements2KHR,requirements)
    EXPORT(GetVulkanGraphicsDevice2KHR,physical)
    EXPORT(CreateVulkanInstanceKHR,createInstance)
    EXPORT(CreateVulkanDeviceKHR,createDevice)
#undef EXPORT
    *p=nullptr;
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}
extern "C" XrResult xrEnumerateSwapchainImages(XrSwapchain chain,uint32_t cap,uint32_t* n,
                                               XrSwapchainImageBaseHeader *dst) {
    auto eye=reinterpret_cast<Eye*>(chain);
    if (eye!=targets && eye!=targets+1) return XR_ERROR_HANDLE_INVALID;
    *n=prism::count;
    if (!cap) return XR_SUCCESS;
    if (cap<*n) return XR_ERROR_SIZE_INSUFFICIENT;
    auto images=reinterpret_cast<XrSwapchainImageVulkanKHR*>(dst);
    for(uint32_t j=0;j<*n;++j) {
        if(images[j].type!=XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR) return XR_ERROR_VALIDATION_FAILURE;
        images[j].image=eye->image[j];
    }
    return XR_SUCCESS;
}

int main() {
    setbuf(stdout,nullptr);
    MUST(getuid()==2000);
    puts("Prism APK Vulkan backend test, offscreen");
    width=inner=W;
    height=innerHeight=H;
    MUST(init(instance,1));
    const auto& b=*static_cast<const XrGraphicsBindingVulkanKHR*>(binding());
    VkDevice d=b.device;
    VkQueue queue;
    vkGetDeviceQueue(d,b.queueFamilyIndex,b.queueIndex,&queue);
    auto copy=(PFN_vkCmdCopyImageToBuffer)vkGetDeviceProcAddr(d,"vkCmdCopyImageToBuffer");
    MUST(copy);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(b.physicalDevice,&props);
    auto allocate=[&](VkMemoryRequirements req,VkMemoryPropertyFlags flags) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        for (uint32_t i=0;i<props.memoryTypeCount;++i) {
            if ((req.memoryTypeBits&(1u<<i)) && (props.memoryTypes[i].propertyFlags&flags)==flags) {
                ai.memoryTypeIndex=i;
                VkDeviceMemory mem;
                VK(vkAllocateMemory(d,&ai,nullptr,&mem));
                return mem;
            }
        }
        fprintf(stderr,"no matching memory\n");
        exit(4);
    };
    VkMemoryRequirements req;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size=eyeBytes*2;
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer readback;
    VK(vkCreateBuffer(d,&buffer,nullptr,&readback));
    vkGetBufferMemoryRequirements(d,readback,&req);
    auto host=allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(d,readback,host,0));
    void *mapped=nullptr;
    VK(vkMapMemory(d,host,0,VK_WHOLE_SIZE,0,&mapped));
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType=VK_IMAGE_TYPE_2D;
    image.format=VK_FORMAT_R8G8B8A8_UNORM;
    image.extent={W,H,1};
    image.arrayLayers=image.mipLevels=1;
    image.samples=VK_SAMPLE_COUNT_1_BIT;
    image.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    for (auto& eye:targets) for(int i=0;i<count;++i) {
        VK(vkCreateImage(d,&image,nullptr,eye.image+i));
        vkGetImageMemoryRequirements(d,eye.image[i],&req);
        eye.memory[i]=allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK(vkBindImageMemory(d,eye.image[i],eye.memory[i],0));
    }
    XrSwapchain eyes[2]={reinterpret_cast<XrSwapchain>(targets),reinterpret_cast<XrSwapchain>(targets+1)};
    MUST(images(eyes));
    VkCommandPool pool;
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.queueFamilyIndex=b.queueFamilyIndex;
    pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK(vkCreateCommandPool(d,&pc,nullptr,&pool));
    VkCommandBuffer cmd;
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ca.commandPool=pool;
    ca.commandBufferCount=1;
    VK(vkAllocateCommandBuffers(d,&ca,&cmd));
    VkFence fence;
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(d,&fc,nullptr,&fence));
    auto begin=[&](){
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd,&bi));
    };
    auto submit=[&](){
        VK(vkEndCommandBuffer(cmd));
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount=1;
        info.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(queue,1,&info,fence));
        VK(vkWaitForFences(d,1,&fence,VK_TRUE,3000000000ull));
        VK(vkResetFences(d,1,&fence));
        VK(vkResetCommandBuffer(cmd,0));
    };
    VkImageMemoryBarrier bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    bar.srcQueueFamilyIndex=bar.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    bar.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    bar.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    bar.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    bar.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    begin();
    for(auto& eye:targets) for(auto im:eye.image) {
        bar.image=im;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             0,0,nullptr,0,nullptr,1,&bar);
    }
    submit();
    bar.oldLayout=bar.newLayout;
    bar.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    bar.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    bar.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    uint32_t first[2]={};
    static_assert(count==3);
    for (uint32_t k=0;k<count;k++) {
        float t=k==1 ? 1.f : 0.f;
        Frame f={{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
                 {{-1,1,-1,1},{-1,1,-1,1}},{cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
                 {1,1,1,0}};
        const uint32_t indices[2]={k,k};
        MUST(draw(f,indices));
        begin();
        for(int e=0;e<2;e++) {
            bar.image=targets[e].image[k];
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0,0,nullptr,0,nullptr,1,&bar);
            VkBufferImageCopy region{};
            region.bufferOffset=e*eyeBytes;
            region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            region.imageExtent=image.extent;
            copy(cmd,bar.image,bar.newLayout,readback,1,&region);
        }
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&mb,0,nullptr,0,nullptr);
        submit();
        const auto p=static_cast<const uint32_t*>(mapped);
        uint32_t hash[2]={2166136261u,2166136261u};
        unsigned different=0;
        for (int i=0;i<N;i++) {
            different+=p[i]!=p[N+i];
            for(int e=0;e<2;e++) {
                uint32_t px=p[N*e+i];
                MUST((px>>24)==255 && (px&0xffffff));
                hash[e]=(hash[e]^px)*16777619u;
            }
        }
        printf("APK_VULKAN frame=%u eyes=%dx%dx2 hash=%08x/%08x changed=%u\n",k,W,H,hash[0],hash[1],different);
        MUST(different>N/1000);
#ifdef PRISM_MOTION
        MUST(publishMotion("vulkan", k, p, false));
#else
        if(!k) preview("apk-vulkan",p,false);
#endif
        for (int e=0;e<2;++e) {
            if(!k) first[e]=hash[e];
            else MUST((first[e]==hash[e])==(k==2));
        }
    }
    shutdownImages();
    vkDestroyFence(d,fence,nullptr);
    vkDestroyCommandPool(d,pool,nullptr);
    vkUnmapMemory(d,host);
    vkDestroyBuffer(d,readback,nullptr);
    vkFreeMemory(d,host,nullptr);
    for (auto& eye:targets) for(int i=0;i<count;i++) {
        vkDestroyImage(d,eye.image[i],nullptr);
        vkFreeMemory(d,eye.memory[i],nullptr);
    }
    shutdown();
    puts("APK_VULKAN_PASS");
    return 0;
}
