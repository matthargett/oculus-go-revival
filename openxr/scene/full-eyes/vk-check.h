// SPDX-License-Identifier: GPL-2.0-only
// Included inside the Vulkan backend. The shared VrApi images have sampled
// usage but do not promise transfer-source usage. Read them via texelFetch.
#include "check.h"
struct EyeCapture {
    VkDevice d=vk.binding.device;
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkShaderModule module{};
    VkPipeline pipe{};

    bool prepare() {
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=full::bytes;
        b.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VK(vk.CreateBuffer(d,&b,nullptr,&buffer));
        VkMemoryRequirements req;
        vk.GetBufferMemoryRequirements(d,buffer,&req);
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(vk.binding.physicalDevice,&props);
        uint32_t i=0;
        for(;i<props.memoryTypeCount;++i)
            if((req.memoryTypeBits&(1u<<i)) &&
               (props.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) break;
        if(i==props.memoryTypeCount) return false;
        VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mem.memoryTypeIndex=i;
        mem.allocationSize=req.size;
        VK(vkAllocateMemory(d,&mem,nullptr,&memory));
        VK(vk.BindBufferMemory(d,buffer,memory,0));
        constexpr auto texture=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        constexpr auto storage=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        VkDescriptorSetLayoutBinding slots[4]{};
        for(i=0;i<4;++i) slots[i]={i,i==3?storage:texture,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount=4;
        info.pBindings=slots;
        VK(vk.CreateDescriptorSetLayout(d,&info,nullptr,&setLayout));
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;
        pl.pSetLayouts=&setLayout;
        VK(vkCreatePipelineLayout(d,&pl,nullptr,&layout));
        VkDescriptorPoolSize sizes[]={{texture,3},{storage,1}};
        VkDescriptorPoolCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        ds.maxSets=1;
        ds.poolSizeCount=2;
        ds.pPoolSizes=sizes;
        VK(vk.CreateDescriptorPool(d,&ds,nullptr,&pool));
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorSetCount=1;
        alloc.descriptorPool=pool;
        alloc.pSetLayouts=&setLayout;
        VK(vk.AllocateDescriptorSets(d,&alloc,&set));
        if(!shader(eyeShader,module)) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.layout=layout;
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.module=module;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.pName="main";
        VK(vk.CreateComputePipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&pipe));
        return true;
    }

    void record(VkCommandBuffer cmd,Target left,Target right) {
        const Target src[]={vk.stereo[1],left,right};
        VkDescriptorImageInfo images[3]{};
        VkDescriptorBufferInfo pixels{buffer,0,full::bytes};
        VkWriteDescriptorSet writes[4]{};
        VkImageMemoryBarrier barriers[3]{};
        constexpr auto sample=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        constexpr auto color=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        for(uint32_t i=0;i<4;++i) {
            auto &w=writes[i];
            w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.descriptorCount=1;
            w.dstSet=set;
            w.dstBinding=i;
            if(i==3) {
                w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                w.pBufferInfo=&pixels;
                continue;
            }
            images[i]={vk.sampler,src[i].view,sample};
            w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo=&images[i];
            auto &b=barriers[i];
            b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.image=src[i].image;
            b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,i?1u:2u};
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.oldLayout=i?color:sample;
            b.newLayout=sample;
            b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        }
        vk.UpdateDescriptorSets(d,4,writes,0,nullptr);
        constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        constexpr auto render=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        vkCmdPipelineBarrier(cmd,render|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,compute,
            0,0,nullptr,0,nullptr,3,barriers);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vk.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        vk.CmdDispatch(cmd,full::W/8,full::H/8,1);
        for(auto &b:barriers) {
            b.newLayout=b.oldLayout;
            b.oldLayout=sample;
            b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;
            b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        }
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,compute,render|VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,3,barriers);
    }

    bool read() {
        void *ptr=nullptr;
        VK(vk.MapMemory(d,memory,0,VK_WHOLE_SIZE,0,&ptr));
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory=memory;
        range.size=VK_WHOLE_SIZE;
        bool ok=vk.InvalidateMappedMemoryRanges(d,1,&range)==VK_SUCCESS &&
            full::compare("Vulkan",static_cast<const uint32_t*>(ptr));
        vk.UnmapMemory(d,memory);
        return ok;
    }
    ~EyeCapture() {
        if(pipe) vkDestroyPipeline(d,pipe,nullptr);
        if(module) vkDestroyShaderModule(d,module,nullptr);
        if(pool) vk.DestroyDescriptorPool(d,pool,nullptr);
        if(layout) vkDestroyPipelineLayout(d,layout,nullptr);
        if(setLayout) vkDestroyDescriptorSetLayout(d,setLayout,nullptr);
        if(buffer) vk.DestroyBuffer(d,buffer,nullptr);
        if(memory) vkFreeMemory(d,memory,nullptr);
    }
};
