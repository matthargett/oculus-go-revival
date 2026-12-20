# SPDX-License-Identifier: GPL-3.0-only
"""One-time offscreen comparison of two Vulkan resolves on the same input."""
from pathlib import Path


def apply(source):
    def edit(old,new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('unexpected resolve comparison source at '+old)
        source=source.replace(old,new)
    edit('#include "build/shaders.h"', '''#include "build/shaders.h"
#include "build/reference.h"
#include <math.h>''')
    edit('    Pipeline scene, bounce, resolve;', '''    Pipeline scene, bounce, resolve;
    Pipeline reference;
    VkImage scratch;
    VkDeviceMemory scratchMemory;
    Target scratchTarget;
    int comparisonEye;''')
    edit('shader(vk_resolve_vert,stages[0].module)', '''(&p==&vk.reference ? shader(ref_resolve_vert,stages[0].module)
                                                          : shader(vk_resolve_vert,stages[0].module))''')
    edit('shader(vk_resolve_frag,stages[1].module);', '''(&p==&vk.reference ? shader(ref_resolve_frag,stages[1].module)
                                               : shader(vk_resolve_frag,stages[1].module));''')
    edit('    return verifyStereo();','    return verifyStereo() && compareResolve();')
    edit('static bool verifyStereo();','static bool verifyStereo();\nstatic bool compareResolve();')
    edit('    if (!indices) {\n        for (uint32_t i=0;i<2;++i) {','''    if (!indices && vk.scratch) {
        // Draw both variants into one private image. Copy after each draw
        // before overwriting, preserving the identical sampled bounce layer.
        for (uint32_t variant=0;variant<2;++variant) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.image=vk.scratch;
            b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                0,0,nullptr,0,nullptr,1,&b);
            pass(variant?vk.resolve:vk.reference,vk.scratchTarget,width,vk.comparisonEye);
            b.oldLayout=b.newLayout;
            b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,0,nullptr,0,nullptr,1,&b);
            VkBufferImageCopy copy{};
            copy.bufferOffset=VkDeviceSize(variant)*width*height*4;
            copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageExtent={uint32_t(width),uint32_t(height),1};
            vk.CmdCopyImageToBuffer(cmd,b.image,b.newLayout,vk.readback.buffer,1,&copy);
        }
        VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        read.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        read.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
            0,1,&read,0,nullptr,0,nullptr);
    } else if (!indices) {
        for (uint32_t i=0;i<2;++i) {''')
    edit('bool draw(const Frame &f,const uint32_t indices[2]) {', '''static void releaseComparison() {
    const auto d=vk.binding.device;
    if (vk.scratchTarget.fb) vkDestroyFramebuffer(d,vk.scratchTarget.fb,nullptr);
    if (vk.scratchTarget.view) vkDestroyImageView(d,vk.scratchTarget.view,nullptr);
    if (vk.scratch) vkDestroyImage(d,vk.scratch,nullptr);
    if (vk.scratchMemory) vkFreeMemory(d,vk.scratchMemory,nullptr);
    if (vk.reference.pipe) vkDestroyPipeline(d,vk.reference.pipe,nullptr);
    if (vk.reference.pass) vkDestroyRenderPass(d,vk.reference.pass,nullptr);
    vk.scratchTarget={};
    vk.scratch={};
    vk.scratchMemory={};
    vk.reference={};
}

static bool compareResolve() {
    if (width!=1280 || height!=1440) return false;
    timespec t0,t1;
    clock_gettime(CLOCK_MONOTONIC,&t0);
    const auto d=vk.binding.device;
    const auto physical=vk.binding.physicalDevice;
    const auto cmd=vk.cmds[0];
    const auto fence=vk.done[0];
    const uint32_t pixels=uint32_t(width)*height;
    if (!pipeline(vk.reference,false)) return false;
    VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.imageType=VK_IMAGE_TYPE_2D;
    im.format=format;
    im.extent={uint32_t(width),uint32_t(height),1};
    im.mipLevels=im.arrayLayers=1;
    im.samples=VK_SAMPLE_COUNT_1_BIT;
    im.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VK(vkCreateImage(d,&im,nullptr,&vk.scratch));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(d,vk.scratch,&req);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(physical,&props);
    VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    auto &index=mem.memoryTypeIndex;
    while (index<props.memoryTypeCount &&
        (!(req.memoryTypeBits&(1u<<index)) ||
         !(props.memoryTypes[index].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) ++index;
    if (index==props.memoryTypeCount) return false;
    mem.allocationSize=req.size;
    VK(vkAllocateMemory(d,&mem,nullptr,&vk.scratchMemory));
    VK(vkBindImageMemory(d,vk.scratch,vk.scratchMemory,0));
    if (!target(vk.scratchTarget,vk.scratch,false)) return false;
    if (!vk.readback.init(physical,d,pixels*8/RenderUniforms::stride,VK_SHADER_STAGE_FRAGMENT_BIT,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return false;
    for (int pose=0;pose<2;++pose) {
        Frame f{};
        f.anim[0]=f.anim[2]=1.f;
        f.opts[0]=f.opts[1]=f.opts[2]=1.f;
        for (int eye=0;eye<2;++eye) {
            f.eye[eye][0]=eye?.032f:-.032f;
            const float pitch=(pose?-.43f:-.13f)+(eye?.014f:-.017f);
            const float yaw=(pose?.28f:-.11f)+(eye?-.018f:.026f);
            const float cp=cosf(pitch),sp=sinf(pitch),cy=cosf(yaw),sy=sinf(yaw);
            f.rot[eye][0]=cy*sp; f.rot[eye][1]=sy*cp;
            f.rot[eye][2]=-sy*sp; f.rot[eye][3]=cy*cp;
            f.tan[eye][0]=eye?-.76f:-1.09f; f.tan[eye][1]=eye?1.13f:.84f;
            f.tan[eye][2]=eye?-.92f:-1.04f; f.tan[eye][3]=eye?.97f:.89f;
        }
        vk.uniforms.write(0,f);
        for (int eye=0;eye<2;++eye) {
            vk.comparisonEye=eye;
            f.opts[3]=float(eye);
            vk.uniforms.write(1+eye,f);
            if (!record(cmd,0,nullptr)) return false;
            VK(vkResetFences(d,1,&fence));
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount=1;
            submit.pCommandBuffers=&cmd;
            VK(vkQueueSubmit(vk.queue,1,&submit,fence));
            VK(vkWaitForFences(d,1,&fence,VK_TRUE,2000000000ull));
            const auto *p=static_cast<const uint32_t *>(vk.readback.data);
            uint32_t changed=0,gt1=0,gt4=0,peak=0,alpha=0,bright=0,dark=0;
            uint64_t total=0,squares=0;
            for (uint32_t i=0;i<pixels;++i) {
                const uint32_t a=p[i],b=p[i+pixels];
                bright+=((a>>8)&255)>120;
                dark+=((a>>8)&255)<90;
                if (a==b) continue;
                ++changed;
                alpha+=(a>>24)!=(b>>24);
                uint32_t error=0;
                for (int shift=0;shift<24;shift+=8) {
                    int delta=int((a>>shift)&255)-int((b>>shift)&255);
                    uint32_t diff=uint32_t(delta>=0?delta:-delta);
                    total+=diff;
                    squares+=diff*diff;
                    if (diff>error) error=diff;
                }
                gt1+=error>1;
                gt4+=error>4;
                if (error>peak) peak=error;
            }
            LOG("XR_RESOLVE_DIFF pose=%d eye=%d size=%dx%d pixels=%u changed=%u gt1=%u gt4=%u peak=%u alpha=%u sum=%llu squares=%llu bright=%u dark=%u",
                pose,eye,width,height,pixels,changed,gt1,gt4,peak,alpha,
                (unsigned long long)total,(unsigned long long)squares,bright,dark);
            if (!bright || !dark || alpha) {
                ERR("XR_RESOLVE_DIFF failed contrast or alpha check");
                return false;
            }
        }
    }
    VK(vkResetCommandBuffer(cmd,0));
    vk.readback.destroy(d);
    releaseComparison();
    clock_gettime(CLOCK_MONOTONIC,&t1);
    LOG("XR_RESOLVE_DIFF done us=%lld staged_bytes=%u target_bytes=%llu",
        1000000ll*(t1.tv_sec-t0.tv_sec)+(t1.tv_nsec-t0.tv_nsec)/1000,
        pixels*8,(unsigned long long)req.size);
    return true;
}

bool draw(const Frame &f,const uint32_t indices[2]) {''')
    edit('    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);',
         '    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);\n    releaseComparison();')
    return source


if __name__=='__main__':
    path=Path('replay-vulkan.cpp')
    path.write_text(apply(path.read_text()))
    # Keep just the two original Vulkan shader modules for the reference.
    generated=Path('build/shaders.h').read_text().splitlines()
    lines=[s.replace('vk_resolve_', 'ref_resolve_') for s in generated
           if s.startswith('constexpr uint32_t vk_resolve_')]
    if len(lines)!=2:
        raise ValueError('missing reference resolve pair')
    Path('build/reference.h').write_text('\n'.join(lines)+'\n')
