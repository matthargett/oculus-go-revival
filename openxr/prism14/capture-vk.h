// SPDX-License-Identifier: GPL-3.0-only
// Included inside wsi after d, screen, CHECK.
struct Capture {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void release() {
        if(buffer) vkDestroyBuffer(d.vk,buffer,nullptr);
        if(memory) vkFreeMemory(d.vk,memory,nullptr);
        buffer=VK_NULL_HANDLE;memory=VK_NULL_HANDLE;
    }
    bool allocate(const HxComposeView *v) {
        if(!screen.readback || !audit::fits(screen.size.width,screen.size.height))return false;
        for(int e=0;e<2;++e)if(v[e].rect.offset.x || v[e].rect.offset.y ||
           v[e].rect.extent.width!=audit::W || v[e].rect.extent.height!=audit::H ||
           v[e].swapchain->width!=audit::W || v[e].swapchain->height!=audit::H)return false;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=audit::Bytes;ci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        CHECK(vkCreateBuffer(d.vk,&ci,nullptr,&buffer));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d.vk,buffer,&req);
        VkPhysicalDeviceMemoryProperties props{};
        vkGetPhysicalDeviceMemoryProperties(go_vk::physical,&props);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;ai.memoryTypeIndex=UINT32_MAX;
        for(uint32_t i=0;i<props.memoryTypeCount;++i) {
            auto flags=props.memoryTypes[i].propertyFlags;
            if(!(req.memoryTypeBits&(1u<<i)) || !(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))continue;
            ai.memoryTypeIndex=i;
            if(flags&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)break;
        }
        if(ai.memoryTypeIndex==UINT32_MAX)return false;
        CHECK(vkAllocateMemory(d.vk,&ai,nullptr,&memory));
        CHECK(vkBindBufferMemory(d.vk,buffer,memory,0));
        return true;
    }
    static void barrier(VkCommandBuffer cmd,VkImage im,VkImageLayout old,VkImageLayout next) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=im;b.oldLayout=old;b.newLayout=next;b.subresourceRange=rg;
        b.srcAccessMask=old==Read?VK_ACCESS_SHADER_READ_BIT:
            old==Color?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask=next==Color?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:
            next==VK_IMAGE_LAYOUT_PRESENT_SRC_KHR?0:VK_ACCESS_TRANSFER_READ_BIT;
        auto src=old==Read?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:
            old==Color?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:VK_PIPELINE_STAGE_TRANSFER_BIT;
        auto dst=next==Color?VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT:
            next==VK_IMAGE_LAYOUT_PRESENT_SRC_KHR?VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT:VK_PIPELINE_STAGE_TRANSFER_BIT;
        vkCmdPipelineBarrier(cmd,src,dst,0,0,nullptr,0,nullptr,1,&b);
    }
    void record(VkCommandBuffer cmd,const VkImage *eye,VkImage window) {
        for(int i=0;i<3;++i) {
            const bool win=i==2;
            VkImage im=win?window:eye[i];
            constexpr auto transfer=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier(cmd,im,win?Color:Read,transfer);
            VkBufferImageCopy region{};
            region.bufferOffset=i*audit::N*sizeof(uint32_t);
            region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            region.imageExtent={win?screen.size.width:audit::W,win?screen.size.height:audit::H,1};
            vkCmdCopyImageToBuffer(cmd,im,transfer,buffer,1,&region);
            barrier(cmd,im,transfer,win?VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:Color);
        }
        VkMemoryBarrier cpu{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        cpu.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        cpu.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,
                             1,&cpu,0,nullptr,0,nullptr);
    }
    bool read(VkFence fence) {
        CHECK(vkWaitForFences(d.vk,1,&fence,VK_TRUE,TimeoutNs));
        void *ptr=nullptr;
        CHECK(vkMapMemory(d.vk,memory,0,VK_WHOLE_SIZE,0,&ptr));
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory=memory;range.size=VK_WHOLE_SIZE;
        auto result=vkInvalidateMappedMemoryRanges(d.vk,1,&range);
        if(result==VK_SUCCESS) audit::log(static_cast<const uint32_t*>(ptr),screen.size.width,screen.size.height,false,screen.bgra);
        vkUnmapMemory(d.vk,memory);
        release();
        CHECK(result);
        return true;
    }
} capture;
