// SPDX-License-Identifier: MIT
#include "clear.h"
#include "imports.h"
// Included in the guest caps probe. All calls go through Android's public loader.
static void exerciseLists(VkPhysicalDevice gpu, const VkDeviceQueueCreateInfo &q, Props &extensions) {
    constexpr auto name=VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME;
    uint32_t size=extensions.size();
    Props scratch(size);
    if(!size) return;
    uint32_t partial=size-1;
    auto incomplete=vkEnumerateDeviceExtensionProperties(gpu,nullptr,&partial,scratch.data());
    unsigned seen=0, spec=0;
    for(auto &e:extensions) if(!strcmp(e.extensionName,name)){++seen;spec=e.specVersion;}
    LOG("list count=%u version=%u truncResult=%d wrote=%u capacity=%u",seen,spec,incomplete,partial,size-1);
    auto queryCube=[&](VkImageCreateFlags flags) {
        VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
        ext.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
        VkPhysicalDeviceImageFormatInfo2 qi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
        qi.format=VK_FORMAT_R8G8B8A8_UNORM;
        qi.pNext=&ext;
        qi.type=VK_IMAGE_TYPE_2D;
        qi.flags=flags;
        qi.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VkAndroidHardwareBufferUsageANDROID usage{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_USAGE_ANDROID};
        VkExternalImageFormatProperties props{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        props.pNext=&usage;
        VkImageFormatProperties2 out{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        out.pNext=&props;
        auto r=vkGetPhysicalDeviceImageFormatProperties2(gpu,&qi,&out);
        LOG("external flags=%u result=%d maxLayers=%u memoryFeatures=%u usage=%llx",flags,r,
            out.imageFormatProperties.maxArrayLayers,props.externalMemoryProperties.externalMemoryFeatures,
            (unsigned long long)usage.androidHardwareBufferUsage);
    };
    queryCube(0);
    queryCube(VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
#include <vulkan/vulkan_android.h>
    exerciseImports(gpu,q,extensions);
    if (seen!=1 || spec!=1) return;
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    create.queueCreateInfoCount=1;
    create.pQueueCreateInfos=&q;
    create.enabledExtensionCount=1;
    create.ppEnabledExtensionNames=&name;
    VkDevice dev{};
    auto status=vkCreateDevice(gpu,&create,nullptr,&dev);
    LOG("list create=%d",status);
    if(status!=VK_SUCCESS) return;
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
    const VkFormat formats[]={VK_FORMAT_R8G8B8A8_UNORM,VK_FORMAT_R8G8B8A8_SRGB};
    for(uint32_t n:{1u,2u,6u}) for(uint32_t count:{0u,1u,2u}) {
        VkImageFormatListCreateInfoKHR list{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR};
        list.viewFormatCount=count;
        list.pViewFormats=count ? formats : nullptr;
        VkPhysicalDeviceImageFormatInfo2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
        query.pNext=&list; query.type=VK_IMAGE_TYPE_2D;
        query.flags=VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT|(n==6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0);
        query.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        query.format=formats[0];query.tiling=VK_IMAGE_TILING_OPTIMAL;
        VkImageFormatProperties2 properties{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        VkResult r=vkGetPhysicalDeviceImageFormatProperties2(gpu,&query,&properties);
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.pNext=&list;ci.flags=query.flags;ci.imageType=query.type;ci.format=query.format;
        ci.extent={128,128,1};ci.mipLevels=1;ci.arrayLayers=n;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.usage=query.usage;ci.tiling=query.tiling;
        VkImage image{};
        VkDeviceMemory allocation{};
        if (!r) r=vkCreateImage(dev,&ci,nullptr,&image);
        if (!r) {
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(dev,image,&req);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize=req.size;
            while(ai.memoryTypeIndex<memory.memoryTypeCount && !(req.memoryTypeBits&(1u<<ai.memoryTypeIndex)))
                ++ai.memoryTypeIndex;
            r=ai.memoryTypeIndex==memory.memoryTypeCount ? VK_ERROR_FEATURE_NOT_PRESENT :
                vkAllocateMemory(dev,&ai,nullptr,&allocation);
        }
        if (!r) r=vkBindImageMemory(dev,image,allocation,0);
        unsigned views=0;
        for(unsigned i=0;!r && i<(count==1?1u:2u);++i) {
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image=image;view.viewType=n==1 ? VK_IMAGE_VIEW_TYPE_2D :
                n==2 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
            view.format=formats[i];
            view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,n};
            VkImageView v{};
            r=vkCreateImageView(dev,&view,nullptr,&v);
            if(!r) {
                if(n!=1 || clearView(dev,memory,q.queueFamilyIndex,image,v,formats[i])) ++views;
                vkDestroyImageView(dev,v,nullptr);
            }
        }
        LOG("list layers=%u formats=%u result=%d views=%u",n,count,r,views);
        vkDestroyImage(dev,image,nullptr);
        vkFreeMemory(dev,allocation,nullptr);
    }
    vkDestroyDevice(dev,nullptr);
}
