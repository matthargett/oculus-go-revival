// SPDX-License-Identifier: GPL-2.0-only
// Direct Vulkan HAL. No Android framework, surface, loader or OpenXR objects.
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>
#include <math.h>
#include "hal.h"
#include "quality.h"

extern "C" void trace(const char *,...) __attribute__((format(printf,1,2)));
#define LOG(fmt,...) trace("Prism " fmt "\n", ##__VA_ARGS__)
#define ERR LOG
#define REQUIRE(x) do { if (!(x)) { ERR("%d failed: %s",__LINE__,#x); return false; } } while (0)

namespace prism {
constexpr int count=1;
constexpr uint64_t timeout=3000000000ull;
int width,height,inner,innerHeight;
struct Frame { float eye[2][4],rot[2][4],tan[2][4],anim[4],opts[4]; };
static_assert(sizeof(Frame)==128);
struct Binding {
    VkInstance instance;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    uint32_t queueFamilyIndex;
};

#define INSTANCE(F) F(DestroyInstance) F(EnumeratePhysicalDevices) F(GetPhysicalDeviceFeatures2) \
    F(GetPhysicalDeviceMemoryProperties) F(GetPhysicalDeviceQueueFamilyProperties) \
    F(CreateDevice) F(GetDeviceProcAddr)
#define DEVICE(F) F(AllocateCommandBuffers) F(AllocateMemory) F(BeginCommandBuffer) F(BindImageMemory) \
    F(CmdBeginRenderPass) F(CmdBindPipeline) F(CmdEndRenderPass) F(CmdPipelineBarrier) \
    F(CmdPushConstants) F(CreateCommandPool) F(CreateFence) F(CreateFramebuffer) \
    F(CreateGraphicsPipelines) F(CreateImage) F(CreateImageView) F(CreatePipelineLayout) \
    F(CreateRenderPass) F(CreateShaderModule) F(DestroyCommandPool) F(DestroyDescriptorSetLayout) \
    F(DestroyDevice) F(DestroyFence) F(DestroyFramebuffer) F(DestroyImage) F(DestroyImageView) \
    F(DestroyPipeline) F(DestroyPipelineLayout) F(DestroyRenderPass) F(DestroyShaderModule) \
    F(EndCommandBuffer) F(FreeMemory) F(GetDeviceQueue) F(GetImageMemoryRequirements) F(QueueSubmit) \
    F(ResetCommandBuffer) F(ResetFences) F(WaitForFences) F(CmdCopyImageToBuffer) F(CreateBuffer) \
    F(GetBufferMemoryRequirements) F(BindBufferMemory) F(MapMemory) F(UnmapMemory) \
    F(InvalidateMappedMemoryRanges) F(DestroyBuffer)
#define DECL(n) static PFN_vk##n vk##n;
INSTANCE(DECL)
DEVICE(DECL)
#undef DECL
static bool instanceFunctions(PFN_vkGetInstanceProcAddr get,VkInstance i) {
#define GET(n) vk##n=(PFN_vk##n)get(i,"vk" #n); REQUIRE(vk##n);
    INSTANCE(GET)
#undef GET
    return true;
}
static bool deviceFunctions(VkDevice d) {
#define GET(n) vk##n=(PFN_vk##n)vkGetDeviceProcAddr(d,"vk" #n); REQUIRE(vk##n);
    DEVICE(GET)
#undef GET
    return true;
}

static VkImage output[2];
static VkBuffer readback;
static VkDeviceMemory local[2],host;
static bool createOutput(const Binding &,VkFormat);
static void prepareOutput(VkCommandBuffer);
static void copyOutput(VkCommandBuffer);
} // namespace prism

#include "offscreen.inc"

namespace prism {
static VkDeviceSize bytes() { return VkDeviceSize(width)*height*4; }

static bool createOutput(const Binding &b,VkFormat fmt) {
    auto d=b.device;
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(b.physicalDevice,&props);
    auto alloc=[&](VkMemoryRequirements req,VkMemoryPropertyFlagBits flags,VkDeviceMemory &mem) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        for (uint32_t i=0;i<props.memoryTypeCount;i++) {
            if ((req.memoryTypeBits & (1u<<i)) && (props.memoryTypes[i].propertyFlags & flags)) {
                ai.memoryTypeIndex=i;
                VK(vkAllocateMemory(d,&ai,nullptr,&mem));
                return true;
            }
        }
        return false;
    };
    VkMemoryRequirements req;
    VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.imageType=VK_IMAGE_TYPE_2D;
    im.format=fmt;
    im.extent={uint32_t(width),uint32_t(height),1};
    im.mipLevels=im.arrayLayers=1;
    im.samples=VK_SAMPLE_COUNT_1_BIT;
    im.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    for (int i=0;i<2;i++) {
        VK(vkCreateImage(d,&im,nullptr,&output[i]));
        vkGetImageMemoryRequirements(d,output[i],&req);
        REQUIRE(alloc(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,local[i]));
        VK(vkBindImageMemory(d,output[i],local[i],0));
    }
    VkBufferCreateInfo buf{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buf.size=2*bytes();
    buf.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK(vkCreateBuffer(d,&buf,nullptr,&readback));
    vkGetBufferMemoryRequirements(d,readback,&req);
    REQUIRE(alloc(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,host));
    VK(vkBindBufferMemory(d,readback,host,0));
    return true;
}

static void transition(VkCommandBuffer cmd,VkImage im,bool copy) {
    VkImageMemoryBarrier bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    bar.image=im;
    bar.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    bar.srcQueueFamilyIndex=bar.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    bar.oldLayout=copy?VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
    bar.newLayout=copy?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    bar.srcAccessMask=copy?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:0;
    bar.dstAccessMask=copy?VK_ACCESS_TRANSFER_READ_BIT:VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,copy?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        copy?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        0,0,nullptr,0,nullptr,1,&bar);
}

static void prepareOutput(VkCommandBuffer cmd) {
    for (auto im:output) transition(cmd,im,false);
}

static void copyOutput(VkCommandBuffer cmd) {
    for (int i=0;i<2;i++) {
        transition(cmd,output[i],true);
        VkBufferImageCopy copy{};
        copy.bufferOffset=bytes()*i;
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={uint32_t(width),uint32_t(height),1};
        vkCmdCopyImageToBuffer(cmd,output[i],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
    }
    VkMemoryBarrier hostRead{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    hostRead.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    hostRead.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                         0,1,&hostRead,0,nullptr,0,nullptr);
}

static bool run(Driver *drv) {
    Quality q;
    REQUIRE(quality(q,"","","",""));
    width=q.width; height=q.height; inner=q.inner; innerHeight=q.innerHeight;
    REQUIRE(width==1024 && height==1024 && inner==384 && innerHeight==384);
    REQUIRE(init(drv));
    LOG("offscreen scene + bounce 384x384, resolve 1024x1024 per eye");
    REQUIRE(images());
    auto d=vk.binding.device;
    void *mapped;
    VK(vkMapMemory(d,host,0,VK_WHOLE_SIZE,0,&mapped));
    VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
    range.memory=host;
    range.size=VK_WHOLE_SIZE;
    uint32_t first[2]={};
    const uint32_t indices[2]={};
    const auto pixels=bytes()/4;
    for (int frame=0;frame<3;frame++) {
        float t=frame==1?1.f:0.f;
        Frame f={{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
            {{-1,1,-1,1},{-1,1,-1,1}},{cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
            {float(inner)/width,float(innerHeight)/height,q.center,0}};
        REQUIRE(draw(f,indices));
        VK(vkWaitForFences(d,1,vk.done,VK_TRUE,timeout));
        VK(vkInvalidateMappedMemoryRanges(d,1,&range));
        auto data=static_cast<const uint32_t *>(mapped);
        uint32_t hash[2]={2166136261u,2166136261u};
        unsigned changed=0,opaque[2]={},lit[2]={};
        for (size_t p=0;p<pixels;p++) {
            changed+=data[p]!=data[p+pixels];
            for (int i=0;i<2;i++) {
                uint32_t v=data[p+pixels*i];
                hash[i]=(hash[i]^v)*16777619u;
                opaque[i]+=(v>>24)==255;
                lit[i]+=(v&0xffffff)!=0;
            }
        }
        LOG("frame=%d hashes=%08x/%08x eye_diff=%u opaque=%u/%u lit=%u/%u",
            frame,hash[0],hash[1],changed,opaque[0],opaque[1],lit[0],lit[1]);
        REQUIRE(changed>pixels/1000 && hash[0]!=hash[1]);
        for (int i=0;i<2;i++) {
            REQUIRE(opaque[i]==pixels && lit[i]>pixels/2);
            if (!frame) first[i]=hash[i];
            else REQUIRE((hash[i]==first[i])==(frame==2));
        }
    }
    vkUnmapMemory(d,host);
    shutdownImages();
    for (int i=0;i<2;i++) {
        vkDestroyImage(d,output[i],nullptr);
        vkFreeMemory(d,local[i],nullptr);
    }
    vkDestroyBuffer(d,readback,nullptr);
    vkFreeMemory(d,host,nullptr);
    shutdown();
    return true;
}
} // namespace prism

extern "C" int prism_run(Driver *drv) {
    bool ok=prism::run(drv);
    LOG("offscreen %s",ok?"PASS":"FAIL");
    return ok?0:1;
}
