// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "measure.h"
namespace prism::measure {
struct Vulkan {
    VkQueryPool pool;
    double period;
    uint64_t mask;
    bool used[count];
    void init(const XrGraphicsBindingVulkanKHR &b) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(b.physicalDevice,&properties);
        uint32_t n=16;
        VkQueueFamilyProperties families[16];
        vkGetPhysicalDeviceQueueFamilyProperties(b.physicalDevice,&n,families);
        uint32_t bits=b.queueFamilyIndex<n?families[b.queueFamilyIndex].timestampValidBits:0;
        period=properties.limits.timestampPeriod;
        if(!bits || bits>64 || !(period>0)){
            LOG("XR_TIMER Vulkan unsupported bits=%u period_ns=%.6f",bits,period);
            return;
        }
        mask=~uint64_t(0)>>(64-bits);
        VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        ci.queryType=VK_QUERY_TYPE_TIMESTAMP;
        ci.queryCount=count*4;
        if(vkCreateQueryPool(b.device,&ci,nullptr,&pool)!=VK_SUCCESS)pool=VK_NULL_HANDLE;
        LOG("XR_TIMER Vulkan enabled=%d bits=%u period_ns=%.6f",!!pool,bits,period);
    }
    void collect(VkDevice d,uint32_t slot) {
        if(!pool || !used[slot])return;
        uint64_t times[4]{};
        auto result=vkGetQueryPoolResults(d,pool,slot*4,4,sizeof(times),times,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT);
        if(result==VK_SUCCESS) {
            double span[3];
            for(int i=0;i<3;i++)span[i]=double((times[i+1]-times[i]) & mask)*period;
            stats.sample(span[0],span[1],span[2],span[0]+span[1]+span[2]);
        } else if(result==VK_NOT_READY) ++stats.busy;
        else ++stats.bad;
    }
    void stamp(VkCommandBuffer cmd,uint32_t slot,int index) {
        if(!pool)return;
        if(!index){
            vkCmdResetQueryPool(cmd,pool,slot*4,4);
            used[slot]=true;
        }
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,pool,slot*4+index);
    }
    void close(VkDevice d) {
        if(pool)vkDestroyQueryPool(d,pool,nullptr);
        *this={};
        stats={};
    }
};
static Vulkan timer;
}
