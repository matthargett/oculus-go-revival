// SPDX-License-Identifier: Apache-2.0
// Host test using NDK Vulkan headers. No driver or headset required.
#include <atomic>
#include <cassert>
#include <vulkan/vulkan.h>
#include "query.h"

static int calls[2];
static const void *tail;
static bool expectExternal;
template<int N>
static VkResult VKAPI_CALL inspect(VkPhysicalDevice,
                                    const VkPhysicalDeviceImageFormatInfo2 *in,
                                    VkImageFormatProperties2 *out) {
    ++calls[N];
    assert(in->flags==VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT);
    auto next=in->pNext;
    if(expectExternal) {
        auto ext=static_cast<const VkPhysicalDeviceExternalImageFormatInfo *>(next);
        assert(ext && ext->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO);
        assert(ext->handleType==VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID);
        next=ext->pNext;
    }
    assert(next==tail);
    out->imageFormatProperties.maxMipLevels=4;
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
}

int main() {
    queries[0]=inspect<0>;
    queries[1]=inspect<1>;
    VkPhysicalDeviceImageFormatInfo2 in{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
    in.flags=VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    VkImageFormatProperties2 out{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
    const VkBaseInStructure sentinel{VK_STRUCTURE_TYPE_MAX_ENUM,nullptr};
    VkImageFormatListCreateInfo hint{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
    VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    ext.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    for(int alias=0;alias<2;alias++) for(int i=0;i<5;++i) {
        expectExternal=i>1;
        tail=&sentinel;
        in.pNext=tail;
        ext.pNext=tail;
        hint.pNext=tail;
        if(i==1) in.pNext=&hint;
        if(i==2) in.pNext=&ext;
        if(i==3) { in.pNext=&ext;ext.pNext=&hint; }
        if(i==4) { in.pNext=&hint;hint.pNext=&ext; }
        auto prevIn=in.pNext, prevExt=ext.pNext, prevHint=hint.pNext;
        auto query=alias ? getFormats<1> : getFormats<0>;
        out.imageFormatProperties.maxMipLevels=0;
        assert(query({},&in,&out)==VK_ERROR_FORMAT_NOT_SUPPORTED);
        assert(out.imageFormatProperties.maxMipLevels==4);
        assert(in.pNext==prevIn && ext.pNext==prevExt && hint.pNext==prevHint);
    }
    assert(calls[0]==5 && calls[1]==5);
}
