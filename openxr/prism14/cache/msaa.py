# SPDX-License-Identifier: GPL-3.0-only
"""Add matched intermediate multisampling to paired Vulkan replay builds."""
from pathlib import Path
import sys

def msaa(s,n,rate):
    def edit(a,b):
        nonlocal s
        if s.count(a)!=1:raise ValueError(a)
        s=s.replace(a,b)
    if n not in ('1','2','4') or rate not in ('0','1') or (n=='1' and rate=='1'):
        raise ValueError('invalid sample count or shading rate')
    if 'const uint32_t masks[]={1,2};' not in s:
        raise ValueError('expected paired multiview subpasses')
    edit('struct Target {',f'''constexpr VkSampleCountFlagBits samplesPerPixel=VK_SAMPLE_COUNT_{n}_BIT;
constexpr bool useMSAA=samplesPerPixel!=VK_SAMPLE_COUNT_1_BIT;
constexpr bool shadePerSample={rate};
constexpr VkImageUsageFlags transientUsage=VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
struct Target {{''')
    edit('    VkImage image[2];', '''    VkImage scratch;
    VkDeviceMemory scratchMemory;
    VkImageView scratchView;
    VkImage image[2];''')
    edit('    fb.pAttachments=&out.view;', '''    VkImageView attachments[]={vk.scratchView,out.view};
    fb.pAttachments=(multi && useMSAA)?attachments:&out.view;
    if (multi && useMSAA) fb.attachmentCount=2;''')
    edit('    sub.pColorAttachments=&ref;', '''    sub.pColorAttachments=&ref;
    VkAttachmentDescription attachments[]={color,color};
    attachments[0].samples=samplesPerPixel;
    attachments[0].storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkAttachmentReference resolve{1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    if (multi && useMSAA) sub.pResolveAttachments=&resolve;''')
    edit('    rp.pAttachments=&color;', '''    rp.pAttachments=(multi && useMSAA)?attachments:&color;
    if (multi && useMSAA) rp.attachmentCount=2;''')
    edit('    samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;', '''    samples.rasterizationSamples=multi?samplesPerPixel:VK_SAMPLE_COUNT_1_BIT;
    if (multi && useMSAA && shadePerSample) {
        samples.sampleShadingEnable=VK_TRUE;
        samples.minSampleShading=1.f;
    }''')
    edit('    if (!views.multiview)', '''    auto props=(PFN_vkGetPhysicalDeviceProperties2)
        vkGetInstanceProcAddr(b.instance,"vkGetPhysicalDeviceProperties2");
    auto formatProps=(PFN_vkGetPhysicalDeviceImageFormatProperties)
        vkGetInstanceProcAddr(b.instance,"vkGetPhysicalDeviceImageFormatProperties");
    if (!props || !formatProps) return false;
    VkPhysicalDeviceMultiviewProperties mv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES};
    VkPhysicalDeviceProperties2 cap{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    cap.pNext=&mv;
    props(b.physicalDevice,&cap);
    VkImageFormatProperties img{},tmp{},direct{};
    auto query=[&](VkImageUsageFlags usage,VkImageFormatProperties &out){
        const auto r=formatProps(b.physicalDevice,format,VK_IMAGE_TYPE_2D,VK_IMAGE_TILING_OPTIMAL,usage,0,&out);
        if (r!=VK_SUCCESS || out.maxArrayLayers<2 ||
            out.maxExtent.width<uint32_t(inner) || out.maxExtent.height<uint32_t(innerHeight))
            out.sampleCounts=0;
    };
    query(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,img);
    query(transientUsage,tmp);
    query(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,direct);
    const auto mask=cap.properties.limits.framebufferColorSampleCounts;
    const auto available=mask & (useMSAA?tmp.sampleCounts:img.sampleCounts);
    const bool valid=views.multiview && mv.maxMultiviewViewCount>=2 &&
        (img.sampleCounts&VK_SAMPLE_COUNT_1_BIT) && (available&samplesPerPixel) &&
        (!shadePerSample || supported.features.sampleRateShading);
    LOG("XR_MSAA requested=%u rate=%d framebuffer=0x%x sampled=0x%x transient=0x%x color=0x%x max_views=%u rate_supported=%u supported=%d",
        unsigned(samplesPerPixel),shadePerSample,mask,img.sampleCounts,tmp.sampleCounts,direct.sampleCounts,
        mv.maxMultiviewViewCount,supported.features.sampleRateShading,valid);
    if (!valid) { ERR("XR_MSAA unsupported, no fallback"); return false; }
    if (!views.multiview)''')
    edit('    dc.pNext=&views;', '''    dc.pNext=&views;
    VkPhysicalDeviceFeatures enabled{};
    if (shadePerSample) {
        enabled.sampleRateShading=VK_TRUE;
        dc.pEnabledFeatures=&enabled;
    }''')
    a=s.index('    VK(vkCreateImage(d,&im,nullptr,&vk.image[i]));')
    b=s.index('    if (!target(vk.stereo[i]',a)
    scratch=s[a:b].replace('vk.image[i]','vk.scratch').replace('vk.memory[i]','vk.scratchMemory')
    scratch=scratch.replace('while (index<props.memoryTypeCount', '''for (;index<props.memoryTypeCount;++index)
        if ((req.memoryTypeBits&(1u<<index)) &&
            (props.memoryTypes[index].propertyFlags&VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)) break;
    if (index==props.memoryTypeCount) index=0;
    while (index<props.memoryTypeCount''')
    edit(s[a:b],s[a:b]+'''    if (!i && useMSAA) {
        im.usage=transientUsage;
        im.samples=samplesPerPixel;
'''+''.join('    '+line for line in scratch.splitlines(keepends=True))+'''        LOG("XR_MSAA samples=%u scratch_bytes=%llu memory_flags=0x%x",
            unsigned(im.samples),static_cast<unsigned long long>(req.size),props.memoryTypes[index].propertyFlags);
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image=vk.scratch;
        v.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        v.format=format;
        v.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,2};
        VK(vkCreateImageView(d,&v,nullptr,&vk.scratchView));
    }
''')
    edit('        pass(i?vk.bounce:vk.scene, vk.stereo[i], inner, -1);', '''        if (useMSAA) {
            // Never overlap transient attachment use across passes or slots.
            VkImageMemoryBarrier recycle=barrier;
            recycle.image=vk.scratch;
            recycle.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&recycle);
        }
        pass(i?vk.bounce:vk.scene, vk.stereo[i], inner, -1);''')
    edit('    const Pipeline *passes[]=', '''    if (vk.scratchView) vkDestroyImageView(d,vk.scratchView,nullptr);
    if (vk.scratch) vkDestroyImage(d,vk.scratch,nullptr);
    if (vk.scratchMemory) vkFreeMemory(d,vk.scratchMemory,nullptr);
    const Pipeline *passes[]=''')
    return s

def sample_inputs(s):
    # Rasterization sample count alone does not move interpolation away
    # from the pixel center on a screen-filling triangle.
    token="        for suffix, source in [('vert', vertex), ('frag', frag)]:"
    if s.count(token)!=1 or s.count("in vec2 uv;")!=1:
        raise ValueError('unexpected shader source')
    return s.replace(token,"""        if multi and not gl:
            frag=frag.replace('layout(location=0) in vec2 uv;', 'layout(location=0) sample in vec2 uv;')
        """+token.strip())


if __name__=='__main__':
    p=Path('replay-vulkan.cpp')
    p.write_text(msaa(p.read_text(),*sys.argv[1:]))
    if sys.argv[2]=='1':
        shader=Path('replay-shaders.py')
        shader.write_text(sample_inputs(shader.read_text()))
