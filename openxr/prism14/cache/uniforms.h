// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <string.h>
#include <vulkan/vulkan.h>

namespace {
// Keep one permanently mapped, host-coherent allocation. Each slot owns a
// separate aligned range until the corresponding submission fence signals.
// Vulkan 1.1 guarantees minUniformBufferOffsetAlignment <= 256 and power of 2.
struct RenderUniforms {
    static constexpr uint32_t stride=256;
    VkDescriptorSetLayout layout{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void *data{};

    bool init(VkPhysicalDevice physical,VkDevice d,uint32_t entries,VkShaderStageFlags stages,VkBufferUsageFlags extra=0) {
        const auto type=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        VkDescriptorSetLayoutBinding slot{0,type,1,stages};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount=1;li.pBindings=&slot;
        if(vkCreateDescriptorSetLayout(d,&li,nullptr,&layout)!=VK_SUCCESS)return false;
        VkDescriptorPoolSize size{type,1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&size;
        if(vkCreateDescriptorPool(d,&pi,nullptr,&pool)!=VK_SUCCESS)return false;
        VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ds.descriptorPool=pool;ds.descriptorSetCount=1;ds.pSetLayouts=&layout;
        if(vkAllocateDescriptorSets(d,&ds,&set)!=VK_SUCCESS)return false;

        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size=entries*stride;
        ci.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|extra;
        if(vkCreateBuffer(d,&ci,nullptr,&buffer)!=VK_SUCCESS)return false;
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,buffer,&req);
        VkPhysicalDeviceMemoryProperties mem{};
        vkGetPhysicalDeviceMemoryProperties(physical,&mem);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=req.size;
        constexpr auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        auto &m=ai.memoryTypeIndex;
        for(;m<mem.memoryTypeCount;++m)if((req.memoryTypeBits&(1u<<m)) &&
            (mem.memoryTypes[m].propertyFlags&flags)==flags)break;
        if(m==mem.memoryTypeCount)return false;
        if(vkAllocateMemory(d,&ai,nullptr,&memory)!=VK_SUCCESS ||
           vkBindBufferMemory(d,buffer,memory,0)!=VK_SUCCESS ||
           vkMapMemory(d,memory,0,ci.size,0,&data)!=VK_SUCCESS)return false;
        memset(data,0,ci.size);

        VkDescriptorBufferInfo info{buffer,0,stride};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=set;write.descriptorCount=1;write.descriptorType=type;
        write.pBufferInfo=&info;
        vkUpdateDescriptorSets(d,1,&write,0,nullptr);
        return true;
    }
    template<typename T> void write(uint32_t index,const T &value) {
        static_assert(sizeof(T)<=stride);
        memcpy(static_cast<char*>(data)+index*stride,&value,sizeof(T));
    }
    void bind(VkCommandBuffer cmd,VkPipelineLayout pipe,uint32_t index) const {
        uint32_t offset=index*stride;
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe,1,1,&set,1,&offset);
    }
    void destroy(VkDevice d) {
        if(data)vkUnmapMemory(d,memory);
        if(pool)vkDestroyDescriptorPool(d,pool,nullptr);
        if(layout)vkDestroyDescriptorSetLayout(d,layout,nullptr);
        if(buffer)vkDestroyBuffer(d,buffer,nullptr);
        if(memory)vkFreeMemory(d,memory,nullptr);
        *this={};
    }
};
}
