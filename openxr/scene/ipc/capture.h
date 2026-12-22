// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace prism {
bool inspectEyes;
namespace {
struct Readback {
    VkBuffer buf;
    VkDeviceMemory mem;
    VkImage images[2][count];

    bool init(VkPhysicalDevice gpu,VkDevice device) {
        VkBufferCreateInfo create{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        create.size=width*2*sizeof(uint32_t);
        create.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(device,&create,nullptr,&buf));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device,buf,&req);
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(gpu,&props);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        while (ai.memoryTypeIndex<props.memoryTypeCount &&
               (!(req.memoryTypeBits&(1u<<ai.memoryTypeIndex)) ||
                !(props.memoryTypes[ai.memoryTypeIndex].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)))
            ++ai.memoryTypeIndex;
        if (ai.memoryTypeIndex==props.memoryTypeCount) return false;
        VK(vkAllocateMemory(device,&ai,nullptr,&mem));
        VK(vkBindBufferMemory(device,buf,mem,0));
        return true;
    }
    static bool active(unsigned frame) {
        return inspectEyes && (frame==7 || frame==14 || frame==20);
    }
    static int row(unsigned frame){return frame==14?720:820;}

    void record(VkCommandBuffer cmd,const uint32_t indices[2],unsigned frame) {
        for (unsigned i=0;i<2;++i) {
            VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            image.image=images[i][indices[i]];
            image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            image.oldLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
            VkBufferImageCopy copy{};
            copy.bufferOffset=i*width*sizeof(uint32_t);
            copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageOffset={0,row(frame),0};
            copy.imageExtent={uint32_t(width),1,1};
            vkCmdCopyImageToBuffer(cmd,image.image,image.newLayout,buf,1,&copy);
            image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            image.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            image.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&image);
        }
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                              0,1,&barrier,0,nullptr,0,nullptr);
    }
    bool inspect(VkDevice device,VkFence fence,unsigned frame) {
        VK(vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_MAX));
        void *addr=nullptr;
        VK(vkMapMemory(device,mem,0,VK_WHOLE_SIZE,0,&addr));
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory=mem;
        range.size=VK_WHOLE_SIZE;
        auto result=vkInvalidateMappedMemoryRanges(device,1,&range);
        if (result!=VK_SUCCESS) { vkUnmapMemory(device,mem); VK(result); }
        auto pixels=static_cast<uint32_t *>(addr);
        uint32_t detail[2]{},hash[2]{},distinct=0;
        for (int x=0;x<width;++x){
            if ((pixels[x]^pixels[width+x])&0xffffff) ++distinct;
            for (int i=0;i<2;++i) {
                uint32_t v=pixels[i*width+x]&0xffffff;
                if (v!=(pixels[i*width]&0xffffff)) ++detail[i];
                hash[i]=(hash[i]*16777619u)^v;
            }
        }
        vkUnmapMemory(device,mem);
        LOG("PrismCheck frame=%u row=%d detail=%u,%u distinct=%u hash=%u,%u",
             frame,row(frame),detail[0],detail[1],distinct,hash[0],hash[1]);
        return true;
    }
    void close(VkDevice device) {
        if (buf) vkDestroyBuffer(device,buf,nullptr);
        if (mem) vkFreeMemory(device,mem,nullptr);
        *this={};
    }
} readback;
}
}
