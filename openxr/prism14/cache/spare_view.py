# SPDX-License-Identifier: GPL-3.0-only
"""Keep both displayed eyes on explicitly retargeted multiview layers."""


def apply(name,source):
    def edit(old,new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('unexpected source at '+old)
        source=source.replace(old,new)

    if name=='shaders.py':
        edit("        vertex += '}\\n'", """        if multi and not gl:
            vertex += 'if(gl_ViewIndex==0)gl_Position=vec4(0.,0.,2.,1.);\\n'
        vertex += '}\\n'""")
        edit("expr=expr.replace('viewID','int(gl_ViewIndex)')",
             "expr=expr.replace('viewID','(int(gl_ViewIndex)>>1)')")
        return source

    edit('    uint32_t mask=3;', '    uint32_t mask=7;')
    edit('    VkImage image[2];', '''    VkImage image[2];
    VkImageView sampled[2];''')
    edit('multi?2u:1u','multi?3u:1u')
    edit('    im.arrayLayers=2;', '    im.arrayLayers=3;')
    edit('barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,2};',
         'barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,3};')
    edit('    uint32_t n=16;', '''    auto getProperties=(PFN_vkGetPhysicalDeviceProperties2)
        vkGetInstanceProcAddr(b.instance,"vkGetPhysicalDeviceProperties2");
    auto getFormat=(PFN_vkGetPhysicalDeviceImageFormatProperties)
        vkGetInstanceProcAddr(b.instance,"vkGetPhysicalDeviceImageFormatProperties");
    if (!getProperties || !getFormat) return false;
    VkPhysicalDeviceMultiviewProperties limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    props.pNext=&limits;
    getProperties(b.physicalDevice,&props);
    VkImageFormatProperties image{};
    VK(getFormat(b.physicalDevice,format,VK_IMAGE_TYPE_2D,VK_IMAGE_TILING_OPTIMAL,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,0,&image));
    if (limits.maxMultiviewViewCount<3 || props.properties.limits.maxImageArrayLayers<3 ||
        image.maxArrayLayers<3 || image.maxExtent.width<uint32_t(inner) ||
        image.maxExtent.height<uint32_t(innerHeight)) {
        ERR("Spare replay needs three renderable, sampleable multiview layers");
        return false;
    }
    uint32_t n=16;''')
    edit('    VkPhysicalDeviceMemoryProperties props;', '''    if (!i) {
        // Query an otherwise identical two-layer image, without allocating
        // backing storage. Both intermediates have the same dimensions.
        VkImageCreateInfo baseline=im;
        baseline.arrayLayers=2;
        VkImage two;
        VK(vkCreateImage(d,&baseline,nullptr,&two));
        VkMemoryRequirements base;
        vkGetImageMemoryRequirements(d,two,&base);
        vkDestroyImage(d,two,nullptr);
        LOG("XR_SPARE pair_bytes=%llu extra_bytes=%lld",
            2ull*req.size,2ll*(int64_t(req.size)-int64_t(base.size)));
    }
    VkPhysicalDeviceMemoryProperties props;''')
    edit('    VkDescriptorImageInfo info{vk.sampler,vk.stereo[i].view,', '''    // The clipped layer is undefined and must never be sampled. The
    // restricted view exposes layers 1 and 2 as sampler indices 0 and 1.
    VkImageViewCreateInfo read{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    read.image=vk.image[i];
    read.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    read.format=format;
    read.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,1,2};
    VK(vkCreateImageView(d,&read,nullptr,&vk.sampled[i]));
    VkDescriptorImageInfo info{vk.sampler,vk.sampled[i],''')
    edit('        release(vk.stereo[i]);', '''        release(vk.stereo[i]);
        if (vk.sampled[i]) vkDestroyImageView(d,vk.sampled[i],nullptr);''')
    edit('Vulkan 1.1 native multiview enabled mask=3',
         'Vulkan 1.1 multiview replay mask=7 eyes=1,2')
    return source
