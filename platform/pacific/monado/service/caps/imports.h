// SPDX-License-Identifier: MIT
// Exercise the AHB importer path independently of private VkImage allocations.
// vkGetImageMemoryRequirements is valid only after binding an AHB-backed image.
static void exerciseImports(VkPhysicalDevice gpu, const VkDeviceQueueCreateInfo &q,
                            const Props &extensions) {
    constexpr auto ahb=VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME;
    constexpr auto listName=VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME;
    constexpr auto handle=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    if(!has(extensions,ahb)) { LOG("import missing AHB"); return; }
    Names names{ahb,VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
    bool lists=has(extensions,listName);
    if(lists) names.push_back(listName);
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    create.queueCreateInfoCount=1;
    create.pQueueCreateInfos=&q;
    create.enabledExtensionCount=names.size();
    create.ppEnabledExtensionNames=names.data();
    VkDevice dev{};
    const auto status=vkCreateDevice(gpu,&create,nullptr,&dev);
    LOG("import create=%d lists=%d",status,lists);
    if(status!=VK_SUCCESS) return;
    auto get=reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
        vkGetDeviceProcAddr(dev,"vkGetAndroidHardwareBufferPropertiesANDROID"));
    if(!get) { LOG("import missing get"); vkDestroyDevice(dev,nullptr); return; }
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
    const VkFormat formats[]={VK_FORMAT_R8G8B8A8_UNORM,VK_FORMAT_R8G8B8A8_SRGB};
    const char *orders[]={"external","external-list","list-external"};
    for(unsigned order=0;order<(lists?3u:1u);++order) {
        // Alternate pNext order in both the format query and image creation.
        // As in Dawn, include a zero external format on the create path for RGBA.
        VkImageFormatListCreateInfoKHR list{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR};
        list.viewFormatCount=2;
        list.pViewFormats=formats;
        auto chain=[&](auto &ext, const void *tail)->const void * {
            if(order==2) { list.pNext=&ext; ext.pNext=tail; return &list; }
            list.pNext=tail;
            ext.pNext=order==1 ? &list : tail;
            return &ext;
        };
        VkPhysicalDeviceExternalImageFormatInfo ext{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
        ext.handleType=handle;
        VkPhysicalDeviceImageFormatInfo2 qi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
        qi.format=formats[0];
        qi.pNext=chain(ext,nullptr);
        qi.type=VK_IMAGE_TYPE_2D;
        qi.tiling=VK_IMAGE_TILING_OPTIMAL;
        qi.flags=VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        qi.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VkExternalImageFormatProperties props{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
        VkImageFormatProperties2 out{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        out.pNext=&props;
        VkResult r=vkGetPhysicalDeviceImageFormatProperties2(gpu,&qi,&out);
        const auto features=props.externalMemoryProperties.externalMemoryFeatures;
        LOG("import order=%s query=%d features=%x maxLayers=%u usage=%x",orders[order],r,features,
            out.imageFormatProperties.maxArrayLayers,qi.usage);
        if(r!=VK_SUCCESS || !(features&VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) continue;
        for(uint32_t n:{1u,2u}) {
            if(out.imageFormatProperties.maxArrayLayers<n) continue;
            AHardwareBuffer_Desc desc{};
            desc.width=desc.height=128;
            desc.layers=n;
            desc.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
            desc.usage=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE|AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
            AHardwareBuffer *buffer=nullptr;
            int rc=AHardwareBuffer_allocate(&desc,&buffer);
            if(rc || !buffer) { LOG("import order=%s layers=%u allocation=%d",orders[order],n,rc); continue; }
            VkAndroidHardwareBufferFormatPropertiesANDROID fp{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
            VkAndroidHardwareBufferPropertiesANDROID bp{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
            bp.pNext=&fp;
            r=get(dev,buffer,&bp);
            if(r!=VK_SUCCESS || fp.format!=formats[0] || !bp.memoryTypeBits || !bp.allocationSize) {
                LOG("import order=%s layers=%u properties=%d format=%d bits=%x",orders[order],n,r,fp.format,bp.memoryTypeBits);
                AHardwareBuffer_release(buffer);
                continue;
            }
            VkExternalFormatANDROID androidFormat{VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID};
            VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
            external.handleTypes=handle;
            VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            ci.pNext=chain(external,&androidFormat);
            ci.flags=qi.flags;ci.imageType=qi.type;ci.format=qi.format;ci.usage=qi.usage;ci.tiling=qi.tiling;
            ci.extent={128,128,1};ci.mipLevels=1;ci.arrayLayers=n;ci.samples=VK_SAMPLE_COUNT_1_BIT;
            VkImage image{};
            VkDeviceMemory allocation{};
            const char *step="image";
            r=vkCreateImage(dev,&ci,nullptr,&image);
            if(!r) {
                VkImportAndroidHardwareBufferInfoANDROID import{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID};
                import.buffer=buffer;
                VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
                dedicated.image=image;dedicated.pNext=&import;
                VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
                ai.pNext=&dedicated;
                ai.memoryTypeIndex=__builtin_ctz(bp.memoryTypeBits);
                ai.allocationSize=bp.allocationSize;
                step="memory";
                r=vkAllocateMemory(dev,&ai,nullptr,&allocation);
            }
            if(!r) { step="bind"; r=vkBindImageMemory(dev,image,allocation,0); }
            unsigned views=0,reads=0;
            bool valid=false;
            if(!r) {
                VkMemoryRequirements req{};
                vkGetImageMemoryRequirements(dev,image,&req);
                valid=(req.memoryTypeBits&bp.memoryTypeBits) && req.size<=bp.allocationSize;
                step="requirements";
            }
            for(auto format:formats) {
                if(r || !valid) break;
                VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                vi.image=image;vi.viewType=n==1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
                vi.format=format;
                vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,n};
                VkImageView view{};
                step=format==formats[0]?"unorm":"srgb";
                r=vkCreateImageView(dev,&vi,nullptr,&view);
                if(!r) {
                    ++views;
                    if(n==1 && clearView(dev,memory,q.queueFamilyIndex,image,view,format)) ++reads;
                    vkDestroyImageView(dev,view,nullptr);
                }
            }
            LOG("import order=%s layers=%u step=%s result=%d valid=%d views=%u readbacks=%u",orders[order],n,step,r,valid,views,reads);
            vkDestroyImage(dev,image,nullptr);
            vkFreeMemory(dev,allocation,nullptr);
            AHardwareBuffer_release(buffer);
        }
    }
    vkDestroyDevice(dev,nullptr);
}
