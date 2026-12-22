// SPDX-License-Identifier: MIT
// Render through each mutable view. sRGB conversion must change the storage bytes.
static bool clearView(VkDevice dev,const VkPhysicalDeviceMemoryProperties &memory,
                      uint32_t family,VkImage image,VkImageView view,VkFormat format) {
    VkRenderPass rp{};
    VkFramebuffer fb{};
    VkBuffer dst{};
    VkDeviceMemory staging{};
    VkCommandPool pool{};
    VkFence fence{};
    VkQueue queue{};
    void *mapped=nullptr;
    vkGetDeviceQueue(dev,family,0,&queue);
    auto test=[&]() -> VkResult {
#define VK_TRY(expr) do { auto result=(expr); if(result!=VK_SUCCESS) return result; } while(0)
        VkAttachmentDescription a{};
        a.format=format;
        a.samples=VK_SAMPLE_COUNT_1_BIT;
        a.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;
        sub.pColorAttachments=&ref;
        VkSubpassDependency dep{0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                               VK_ACCESS_TRANSFER_READ_BIT,0};
        VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rc.attachmentCount=1; rc.pAttachments=&a;
        rc.subpassCount=1;rc.pSubpasses=&sub;
        rc.dependencyCount=1;rc.pDependencies=&dep;
        VK_TRY(vkCreateRenderPass(dev,&rc,nullptr,&rp));
        VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fc.renderPass=rp;fc.attachmentCount=1;fc.pAttachments=&view;
        fc.width=128;fc.height=128;fc.layers=1;
        VK_TRY(vkCreateFramebuffer(dev,&fc,nullptr,&fb));
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=128*128*4;b.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK_TRY(vkCreateBuffer(dev,&b,nullptr,&dst));
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev,dst,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        constexpr auto cpu=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for(;ai.memoryTypeIndex<memory.memoryTypeCount;++ai.memoryTypeIndex){
            const auto i=ai.memoryTypeIndex;
            if((req.memoryTypeBits&(1u<<i)) && (memory.memoryTypes[i].propertyFlags&cpu)==cpu) break;
        }
        if(ai.memoryTypeIndex==memory.memoryTypeCount) return VK_ERROR_FEATURE_NOT_PRESENT;
        VK_TRY(vkAllocateMemory(dev,&ai,nullptr,&staging));
        VK_TRY(vkBindBufferMemory(dev,dst,staging,0));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex=family;
        VK_TRY(vkCreateCommandPool(dev,&pc,nullptr,&pool));
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ac.commandPool=pool;ac.commandBufferCount=1;
        VkCommandBuffer cmd{};
        VK_TRY(vkAllocateCommandBuffers(dev,&ac,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK_TRY(vkBeginCommandBuffer(cmd,&begin));
        VkClearValue clear{};
        for(auto &c:clear.color.float32) c=0.5f;
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass=rp;pass.framebuffer=fb;pass.renderArea.extent={128,128};
        pass.clearValueCount=1;pass.pClearValues=&clear;
        vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdEndRenderPass(cmd);
        VkBufferImageCopy region{};
        region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={128,128,1};
        vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,dst,1,&region);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,
                             1,&host,0,nullptr,0,nullptr);
        VK_TRY(vkEndCommandBuffer(cmd));
        VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_TRY(vkCreateFence(dev,&f,nullptr,&fence));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        VK_TRY(vkQueueSubmit(queue,1,&submit,fence));
        VK_TRY(vkWaitForFences(dev,1,&fence,VK_TRUE,UINT64_MAX));
        VK_TRY(vkMapMemory(dev,staging,0,b.size,0,&mapped));
        return VK_SUCCESS;
#undef VK_TRY
    };
    auto result=test();
    unsigned bad=0;
    if(result==VK_SUCCESS) {
        auto *p=static_cast<const uint8_t *>(mapped);
        const int expected=format==VK_FORMAT_R8G8B8A8_SRGB ? 188 : 128;
        for(int i=0;i<128*128;++i) {
            bad+=abs(p[i*4]-expected)>1 || abs(p[i*4+1]-expected)>1 ||
                 abs(p[i*4+2]-expected)>1 || abs(p[i*4+3]-128)>1;
        }
        LOG("list readback format=%d rgb=%u alpha=%u incorrect=%u/16384",format,p[0],p[3],bad);
        vkUnmapMemory(dev,staging);
    } else LOG("list readback format=%d failure=%d",format,result);
    vkDestroyFence(dev,fence,nullptr);
    vkDestroyCommandPool(dev,pool,nullptr);
    vkDestroyBuffer(dev,dst,nullptr);
    vkFreeMemory(dev,staging,nullptr);
    vkDestroyFramebuffer(dev,fb,nullptr);
    vkDestroyRenderPass(dev,rp,nullptr);
    return result==VK_SUCCESS && !bad;
}
