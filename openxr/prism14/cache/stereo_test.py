# SPDX-License-Identifier: GPL-3.0-only
"""Check for stale view replay at startup, before any displayed frames."""

def apply(source,first):
    def edit(a,b):
        nonlocal source
        if source.count(a)!=1:
            raise ValueError('unexpected source at '+a)
        source=source.replace(a,b)
    edit('#include "prism.h"','#include "prism.h"\n#include <time.h>')
    edit('F(CmdDraw)', 'F(CmdDraw) F(CmdCopyImageToBuffer)')
    edit('    RenderUniforms uniforms;', '''    RenderUniforms uniforms,readback;
    bool freshOnly;''')
    usage='VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT'
    if source.count(usage)!=1+first:
        raise ValueError('unexpected intermediate usage')
    source=source.replace(usage,usage+'|VK_IMAGE_USAGE_TRANSFER_SRC_BIT')
    edit('bool images(XrSwapchain eyes[2]) {', '''static bool verifyStereo();
bool images(XrSwapchain eyes[2]) {''')
    edit('''    return true;
}

static bool record(VkCommandBuffer cmd,uint32_t slot,const uint32_t indices[2]) {''', '''    return verifyStereo();
}

static bool record(VkCommandBuffer cmd,uint32_t slot,const uint32_t indices[2]) {''')
    edit('    for (int i=0;i<2;++i) pass(vk.resolve,','''    // A null indices array is a hidden startup draw. No external image
    // was acquired and none may be referenced until after session start.
    if (!indices) {
        for (uint32_t i=0;i<2;++i) {
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.image=vk.image[i];
            b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,FIRST_LAYER,2};
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
            VkBufferImageCopy copy{};
            copy.bufferOffset=i*8;
            copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,FIRST_LAYER,2};
            copy.imageOffset={inner/2,innerHeight/2,0};
            copy.imageExtent={1,1,1};
            vk.CmdCopyImageToBuffer(cmd,b.image,b.newLayout,vk.readback.buffer,1,&copy);
        }
        VkMemoryBarrier read{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        read.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        read.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
            0,1,&read,0,nullptr,0,nullptr);
    } else for (int i=0;i<2;++i) pass(vk.resolve,'''.replace('FIRST_LAYER',str(first)))
    edit('bool draw(const Frame &f,const uint32_t indices[2]) {', '''// Render opposite pitch angles and then exchange them without recording
// again. Real scene alpha is range/10 (sky=1, floor=1.32/10). Bounce alpha
// is floor coverage (sky=0, floor=1). This exercises production shaders
// without modifying the shaders or the visible recording.
static bool verifyStereo() {
    const auto d=vk.binding.device;
    const auto cmd=vk.cmds[0];
    const auto fence=vk.done[0];
    timespec t0,t1;
    clock_gettime(CLOCK_MONOTONIC,&t0);
    if (!vk.readback.init(vk.binding.physicalDevice,d,1,VK_SHADER_STAGE_FRAGMENT_BIT,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return false;
    if (!record(cmd,0,nullptr)) return false;
    for (int test=0;test<3;++test) {
        const int sky=(test==1 || vk.freshOnly)?1:0;
        Frame f{};
        f.anim[0]=f.anim[2]=1.f;
        f.opts[0]=f.opts[1]=f.opts[2]=1.f;
        for (int eye=0;eye<2;++eye) {
            f.rot[eye][0]=(eye==sky?.70710678f:-.70710678f);
            f.rot[eye][3]=.70710678f;
            f.tan[eye][0]=f.tan[eye][2]=-1.f;
            f.tan[eye][1]=f.tan[eye][3]=1.f;
        }
        vk.uniforms.write(0,f);
        VK(vkResetFences(d,1,&fence));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&cmd;
        VK(vkQueueSubmit(vk.queue,1,&submit,fence));
        // Wait before all CPU access and before reusing the same images,
        // command, UBO slot and readback storage across these hidden draws.
        VK(vkWaitForFences(d,1,&fence,VK_TRUE,2000000000ull));
        const auto *p=static_cast<const uint8_t *>(vk.readback.data);
        int scene[]={p[3],p[7]},bounce[]={p[11],p[15]};
        bool pass=scene[sky]>=254 && scene[1-sky]>=32 && scene[1-sky]<=36 &&
                  bounce[sky]<=1 && bounce[1-sky]>=254;
        LOG("XR_STEREO_TEST n=%d sky=%d scene=%d/%d bounce=%d/%d pass=%d",
            test,sky,scene[0],scene[1],bounce[0],bounce[1],pass);
        if (!pass) {
            if (test!=1) {
                ERR("XR_STEREO_TEST abort: stereo motion not confirmed");
                return false;
            }
            // Repeat the failed orientation on a fresh recording. Do not
            // display any frames unless this actually repairs stereo.
            vk.freshOnly=true;
            if (!record(cmd,0,nullptr)) return false;
        }
    }
    VK(vkResetCommandBuffer(cmd,0));
    vk.readback.destroy(d);
    clock_gettime(CLOCK_MONOTONIC,&t1);
    LOG("XR_STEREO_TEST mode=%s bytes=48 elapsed_us=%lld",vk.freshOnly?"fresh":"replay",
        1000000ll*(t1.tv_sec-t0.tv_sec)+(t1.tv_nsec-t0.tv_nsec)/1000);
    return true;
}

bool draw(const Frame &f,const uint32_t indices[2]) {''')
    edit('        vk.valid[slot]=true;', '        vk.valid[slot]=!vk.freshOnly;')
    edit('    vk.uniforms.destroy(d);','    vk.uniforms.destroy(d);\n    vk.readback.destroy(d);')
    return source
