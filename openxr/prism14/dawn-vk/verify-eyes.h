// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace prism::bridge {
// Optional test builds only. Inspect actual acquired runtime images on their
// owning queue before release, then restore COLOR_ATTACHMENT_OPTIMAL.
static bool verify(const Submission& s,unsigned serial) {
    if(serial!=8 && serial!=28)return true;
    auto d=binding.device;
    constexpr VkDeviceSize pixels=1280u*1440u, bytes=4*pixels;
    if(width!=1280 || height!=1440)return false;
    VkCommandPool pool{};VkCommandBuffer cmd{};
    VkFence fence{};VkBuffer dst{};VkDeviceMemory mem{};
    bool pending=false;
    auto run=[&](){
#define TRY(call) do {auto res=(call);if(res!=VK_SUCCESS){ERR("DVK readback %s=%d",#call,res);return false;}}while(false)
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=2*bytes;bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        TRY(vkCreateBuffer(d,&bi,nullptr,&dst));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,dst,&req);
        VkPhysicalDeviceMemoryProperties props{};
        vkGetPhysicalDeviceMemoryProperties(binding.physicalDevice,&props);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        const auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        auto& i=ai.memoryTypeIndex;
        for(;i<props.memoryTypeCount;++i)if((req.memoryTypeBits&(1u<<i)) &&
            (props.memoryTypes[i].propertyFlags&flags)==flags)break;
        if(i==props.memoryTypeCount)return false;
        TRY(vkAllocateMemory(d,&ai,nullptr,&mem));
        TRY(vkBindBufferMemory(d,dst,mem,0));
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex=binding.queueFamilyIndex;
        TRY(vkCreateCommandPool(d,&pi,nullptr,&pool));
        VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool=pool;ci.commandBufferCount=1;ci.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        TRY(vkAllocateCommandBuffers(d,&ci,&cmd));
        VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        beginInfo.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        TRY(vkBeginCommandBuffer(cmd,&beginInfo));
        for(unsigned e=0;e<2;++e) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            b.oldLayout=Color;b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.image=s.targets[e]->image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
            VkBufferImageCopy copy{};
            copy.bufferOffset=e*bytes;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageExtent={1280,1440,1};
            vkCmdCopyImageToBuffer(cmd,b.image,b.newLayout,dst,1,&copy);
            b.oldLayout=b.newLayout;b.newLayout=Color;
            b.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&b);
        }
        VkMemoryBarrier readable{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        readable.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;readable.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&readable,0,nullptr,0,nullptr);
        TRY(vkEndCommandBuffer(cmd));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        TRY(vkCreateFence(d,&fi,nullptr,&fence));
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount=1;si.pCommandBuffers=&cmd;
        TRY(vkQueueSubmit(queue,1,&si,fence));
        pending=true;
        TRY(vkWaitForFences(d,1,&fence,VK_TRUE,2000000000ULL));
        pending=false;
        void* data=nullptr;
        TRY(vkMapMemory(d,mem,0,2*bytes,0,&data));
        auto rgba=static_cast<const uint32_t*>(data);
        unsigned opaque[2]{},lit[2]{},changed=0;
        uint32_t h[2]={2166136261u,2166136261u};
        for(unsigned p=0;p<pixels;++p) {
            changed+=rgba[p]!=rgba[p+pixels];
            for(int e=0;e<2;++e){
                uint32_t v=rgba[p+e*pixels];
                opaque[e]+=(v>>24)==255;
                lit[e]+=(v&0xffffff)!=0;
                h[e]=(h[e]^v)*16777619u;
            }
        }
        // At rest, the luminous ceiling rings form pairs of short
        // green peaks in the upper half. Report both orientations
        // without making a particular physical head pose mandatory.
        for(unsigned e=0;e<2;++e){
            unsigned columns[2]{};
            for(unsigned flip=0;flip<2;++flip)for(unsigned x=128;x<1152;x+=8){
                unsigned bright=0,previous=0;
                for(unsigned y=80;y<500;++y){
                    auto v=rgba[e*pixels+(flip?1439-y:y)*1280+x];
                    if(((v>>8)&255)>=158){++bright;continue;}
                    if(bright>=2 && bright<=20){
                        unsigned line=y-bright;
                        if(previous && line-previous>=32 && line-previous<=80){
                            ++columns[flip];
                            break;
                        }
                        previous=line;
                    }
                    bright=0;
                }
            }
            LOG("DVK ceiling frame=%u eye=%u top=%u bottom=%u",serial,e,columns[0],columns[1]);
        }
        vkUnmapMemory(d,mem);
        static uint32_t first[2];
        if(serial==8){first[0]=h[0];first[1]=h[1];}
        bool ok=changed>pixels/1000 && h[0]!=h[1];
        for(int e=0;e<2;++e)ok &= opaque[e]==pixels && lit[e]>pixels/2 && (serial==8 || h[e]!=first[e]);
        LOG("DVK acquired XR eyes frame=%u %dx%d hash=%08x/%08x diff=%u opaque=%u/%u lit=%u/%u ok=%d",
            serial,width,height,h[0],h[1],changed,opaque[0],opaque[1],lit[0],lit[1],ok);
        return ok;
#undef TRY
    };
    bool ok=run();
    if(pending)vkDeviceWaitIdle(d);
    if(fence)vkDestroyFence(d,fence,nullptr);
    if(pool)vkDestroyCommandPool(d,pool,nullptr);
    if(dst)vkDestroyBuffer(d,dst,nullptr);
    if(mem)vkFreeMemory(d,mem,nullptr);
    return ok;
}
} // namespace prism::bridge
