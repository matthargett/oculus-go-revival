// SPDX-License-Identifier: Apache-2.0
// VK_KHR_image_format_list adds an allocation hint. The Pixel HAL parses it
// in vkCreateImage but rejects it in the physical-device query. Query the
// conservative unrestricted format class. Never drop external-memory data.
//
// Preserve all other nodes. Rebuild only the prefix through the list,
// in stack storage, for structs extending VkPhysicalDeviceImageFormatInfo2.
// Unknown prefix nodes cause the original query to be forwarded unchanged.
struct QueryPrefix {
    VkPhysicalDeviceExternalImageFormatInfo external;
    VkPhysicalDeviceImageDrmFormatModifierInfoEXT drm;
    VkImageStencilUsageCreateInfo stencil;
    VkPhysicalDeviceImageViewImageFormatInfoEXT view;
    VkVideoProfileListInfoKHR video;
    VkImageCompressionControlEXT compression;
    VkOpticalFlowImageFormatInfoNV flow;

    template<typename T>
    const void *copy(T &dst,const void *src) {
        dst=*static_cast<const T *>(src);
        dst.pNext=const_cast<void *>(withoutList(dst.pNext));
        return &dst;
    }

    const void *withoutList(const void *node) {
        if (!node) return nullptr;
        switch(static_cast<const VkBaseInStructure *>(node)->sType) {
        case VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO:
            return static_cast<const VkImageFormatListCreateInfo *>(node)->pNext;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO:
            return copy(external,node);
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT:
            return copy(drm,node);
        case VK_STRUCTURE_TYPE_IMAGE_STENCIL_USAGE_CREATE_INFO:
            return copy(stencil,node);
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_VIEW_IMAGE_FORMAT_INFO_EXT:
            return copy(view,node);
        case VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR:
            return copy(video,node);
        case VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT:
            return copy(compression,node);
        case VK_STRUCTURE_TYPE_OPTICAL_FLOW_IMAGE_FORMAT_INFO_NV:
            return copy(flow,node);
        default:
            return node;
        }
    }
};

using ImageQuery=PFN_vkGetPhysicalDeviceImageFormatProperties2;
static std::atomic<ImageQuery> queries[2];

template<int KHR>
VkResult VKAPI_CALL getFormats(VkPhysicalDevice gpu,const VkPhysicalDeviceImageFormatInfo2 *in,
                                VkImageFormatProperties2 *out) {
    auto fn=queries[KHR].load();
    for(auto *node=static_cast<const VkBaseInStructure *>(in->pNext);node;node=node->pNext) {
        if(node->sType!=VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) continue;
        auto ci=*in;
        QueryPrefix prefix;
        ci.pNext=prefix.withoutList(in->pNext);
        return fn(gpu,&ci,out);
    }
    return fn(gpu,in,out);
}
