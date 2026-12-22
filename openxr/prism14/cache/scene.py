# SPDX-License-Identifier: GPL-3.0-only
"""Record each eye separately to avoid stale first views on the A530."""
from pathlib import Path
import os


def apply(filename, source, subpasses=False, spare=False, probe='', check='0'):
    if check!='0':
        if probe or not (subpasses ^ spare):
            raise ValueError('stereo test requires one uninstrumented multiview variant')
        if check not in ('1','negative') or (check=='negative' and not subpasses):
            raise ValueError('negative control requires paired build')
    if probe and (not subpasses or probe not in ('single','paired')):
        raise ValueError('the MRT probe needs the multiview replay build')
    if subpasses and spare:
        raise ValueError('choose either paired subpasses or a spare view')
    multiview=subpasses or spare
    def edit(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('unexpected source at '+old)
        source=source.replace(old,new)
    def remove(start,end):
        edit(source[source.index(start):source.index(end,source.index(start))],'')
    if filename=='shaders.py':
        edit('layout(push_constant) uniform Frame', 'layout(std140,set=1,binding=0) uniform Frame')
        if check=='negative':
            # Use the original flat view ID for the mask-3 regression.
            return source
        if multiview:
            # Fetch ViewIndex where the eye is used. Retain the multiview
            # extension and leave both GLES stages unchanged.
            edit('        if multi:\n            eye =',
                 '        if gl and multi:\n            eye =')
            edit('        if multi:\n            vertex +=',
                 '        if gl and multi:\n            vertex +=')
            edit("        frag += '\\nvoid main(){color='",
                 """        if multi and not gl:
            expr=expr.replace('viewID','int(gl_ViewIndex)')
        frag += '\\nvoid main(){color='""")
            if spare:
                import spare_view
                return spare_view.apply(filename,source)
            return source
        # GLES remains multiview. Vulkan selects each eye via a uniform.
        if source.count('        if multi:\n')!=3:
            raise ValueError('unexpected multiview stages')
        source=source.replace('        if multi:\n','        if gl and multi:\n')
        edit("        frag += '\\nvoid main(){color='",
             """        if multi and not gl:
            expr=expr.replace('viewID','int(opts.w)')
        frag += '\\nvoid main(){color='""")
    if filename=='vulkan.cpp' and not multiview:
        edit('    Target stereo[2], eyes[2][count];','''    Target layers[2][2], eyes[2][count];
    VkImageView stereo[2];''')
        edit('bool target(Target &out, VkImage image, bool multi) {',
             'bool target(Target &out, VkImage image, bool multi, uint32_t layer=0) {')
        edit('view.viewType=multi?VK_IMAGE_VIEW_TYPE_2D_ARRAY:VK_IMAGE_VIEW_TYPE_2D;',
             'view.viewType=VK_IMAGE_VIEW_TYPE_2D;')
        edit('view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,multi?2u:1u};',
             'view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,layer,1};')
        remove('    uint32_t mask=3;', '    VkRenderPassCreateInfo rp')
        edit('    rp.pNext=multi?&views:nullptr;\n','')
        edit('    if (!target(vk.stereo[i],vk.image[i],true)) return false;', '''    for(uint32_t e=0;e<2;++e)
        if(!target(vk.layers[i][e],vk.image[i],true,e))return false;
    VkImageViewCreateInfo read{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    read.image=vk.image[i];
    read.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    read.format=format;
    read.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,2};
    VK(vkCreateImageView(d,&read,nullptr,&vk.stereo[i]));''')
        edit('vk.stereo[i].view','vk.stereo[i]')
        remove('    auto features=(PFN_vkGetPhysicalDeviceFeatures2)', '    uint32_t n=16;')
        edit('    dc.pNext=&views;\n','')
        edit('Vulkan 1.1 native multiview enabled mask=3', 'Vulkan 1.1 two-pass stereo replay')
        edit('        begin.renderArea.extent={size,uint32_t(eye<0?innerHeight:height)};',
             '        begin.renderArea.extent={size,uint32_t(p.pipe==vk.resolve.pipe?height:innerHeight)};')
        edit('vk.set[eye>=0?1:0]','vk.set[p.pipe==vk.resolve.pipe?1:0]')
        edit('        pass(i?vk.bounce:vk.scene, vk.stereo[i], inner, -1);',
             '''        for(int eye=0;eye<2;++eye)
            pass(i?vk.bounce:vk.scene,vk.layers[i][eye],inner,eye);''')
        edit('        release(vk.stereo[i]);', '''        for(auto target:vk.layers[i])release(target);
        if(vk.stereo[i])vkDestroyImageView(d,vk.stereo[i],nullptr);''')

    if filename=='vulkan.cpp':
        edit('#include "prism.h"', '#include "prism.h"\n#include "../cache/uniforms.h"')
        edit('    uint32_t frame;', '''    RenderUniforms uniforms;
    uint32_t right[count], recorded, submissions;
    bool valid[count];''')
        # If the compositor skips a published pair, there may be no warp
        # read or layout transition before the next resolve into that eye.
        # Order the actual acquired images irrespective of slot pairing.
        edit('struct Target {','struct Target {\n    VkImage image;')
        edit('    view.image=image;', '    out.image=image;\n    view.image=image;')
        edit('    for (int i=0;i<2;++i) pass(vk.resolve,', '''    if (indices) {
        VkImageMemoryBarrier output[2]{};
        for (int i=0;i<2;++i) {
            auto &b=output[i];
            b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.image=vk.eyes[i][indices[i]].image;
            b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.oldLayout=b.newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;
            b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        }
        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,2,output);
    }
    for (int i=0;i<2;++i) pass(vk.resolve,''')
        edit('    VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Frame)};', '''    if(!vk.uniforms.init(vk.binding.physicalDevice,d,count*2,VK_SHADER_STAGE_FRAGMENT_BIT))return false;
    VkDescriptorSetLayout sets[]={vk.setLayout,vk.uniforms.layout};''')
        edit('''    layout.setLayoutCount=layout.pushConstantRangeCount=1;
    layout.pSetLayouts=&vk.setLayout;
    layout.pPushConstantRanges=&push;''', '''    layout.setLayoutCount=2;
    layout.pSetLayouts=sets;''')
        edit('''bool draw(const Frame &f,const uint32_t indices[2]) {
    auto slot=vk.frame++%count;
    VkCommandBuffer cmd=vk.cmds[slot];
    auto fence=&vk.done[slot];
    auto d=vk.binding.device;
    VK(vkWaitForFences(d,1,fence,VK_TRUE,UINT64_MAX));
    VK(vkResetFences(d,1,fence));''', '''static bool record(VkCommandBuffer cmd,uint32_t slot,const uint32_t indices[2]) {''')
        edit('    bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;\n','')
        edit('        Frame constants=f;\n','')
        edit('            constants.opts[3]=float(eye);\n','')
        edit('        vkCmdPushConstants(cmd,vk.layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);',
             '        vk.uniforms.bind(cmd,vk.layout,2*slot+uint32_t(eye));')
        edit('    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};', '''    return true;
}

bool draw(const Frame &f,const uint32_t indices[2]) {
    // Two eyes are acquired independently. A changed right eye invalidates
    // the command buffer indexed by the left eye, never its neighbours.
    uint32_t slot=indices[0];
    if(slot>=count || indices[1]>=count)return false;
    VkCommandBuffer cmd=vk.cmds[slot];
    auto fence=&vk.done[slot];
    auto d=vk.binding.device;
    VK(vkWaitForFences(d,1,fence,VK_TRUE,UINT64_MAX));
    if(!vk.valid[slot] || vk.right[slot]!=indices[1]) {
        if(!record(cmd,slot,indices))return false;
        vk.right[slot]=indices[1];
        vk.valid[slot]=true;
        ++vk.recorded;
    }
    for(int eye=0;eye<2;++eye) {
        Frame constants=f;
        constants.opts[3]=float(eye);
        vk.uniforms.write(2*slot+eye,constants);
    }
    VK(vkResetFences(d,1,fence));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};''')
        edit('    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));','''    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));
    if(++vk.submissions%256==0)LOG("XR_REPLAY api=scene recorded=%u submitted=%u",vk.recorded,vk.submissions);''')
        edit('    if (vk.layout) vkDestroyPipelineLayout(d,vk.layout,nullptr);',
             '    if (vk.layout) vkDestroyPipelineLayout(d,vk.layout,nullptr);\n    vk.uniforms.destroy(d);')
        if multiview:
            # Scene and bounce share the view-indexed frame. Resolves still use
            # independent constants. Update the shared frame only after its fence.
            edit('count*2,VK_SHADER_STAGE_FRAGMENT_BIT','count*3,VK_SHADER_STAGE_FRAGMENT_BIT')
            edit('2*slot+uint32_t(eye)', '3*slot+uint32_t(eye+1)')
            edit('    for(int eye=0;eye<2;++eye) {', '''    vk.uniforms.write(3*slot,f);
    for(int eye=0;eye<2;++eye) {''')
            edit('2*slot+eye,constants','3*slot+1+eye,constants')
            if check!='0':
                import stereo_test
                if check=='negative':
                    return stereo_test.apply(source,0)
                if spare:
                    import spare_view
                    return stereo_test.apply(spare_view.apply(filename,source),1)
            if spare:
                import spare_view
                return spare_view.apply(filename,source)
            if probe=='single':
                from mrt import stamp
                return stamp(source,True)
            edit('    VkPipeline pipe;', '    VkPipeline pipe, right;')
            edit('    uint32_t mask=3;', '''    // The Pixel A530 driver patches the target address in place
    // when a single subpass visits two views. Keep each target fixed.
    const uint32_t masks[]={1,2};
    const uint32_t mask=3;
    const VkSubpassDescription pair[]={sub,sub};''')
            edit('''    views.subpassCount=views.correlationMaskCount=1;
    views.pViewMasks=views.pCorrelationMasks=&mask;''', '''    views.subpassCount=2;
    views.pViewMasks=masks;
    views.correlationMaskCount=1;
    views.pCorrelationMasks=&mask;''')
            edit('    rp.pSubpasses=&sub;', '''    rp.pSubpasses=pair;
    VkSubpassDependency dependency{0,1,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        VK_DEPENDENCY_BY_REGION_BIT};
    if (multi) {
        rp.subpassCount=2;
        rp.dependencyCount=1;
        rp.pDependencies=&dependency;
    }''')
            edit('    for (auto &stage:stages)', '''    if (result==VK_SUCCESS && multi) {
        ci.subpass=1;
        result=vkCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&p.right);
    }
    for (auto &stage:stages)''')
            edit('        vkCmdEndRenderPass(cmd);', '''        if (eye<0) {
            // Multiview subpass transitions invalidate all bound state.
            vkCmdNextSubpass(cmd,VK_SUBPASS_CONTENTS_INLINE);
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.right);
            if (p.pipe!=vk.scene.pipe)
                vk.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,
                    vk.layout,0,1,&vk.set[0],0,nullptr);
            vk.uniforms.bind(cmd,vk.layout,3*slot);
            vk.CmdDraw(cmd,3,1,0,0);
        }
        vkCmdEndRenderPass(cmd);''')
            edit('        if (pipeline->pipe)', '''        if (pipeline->right) vkDestroyPipeline(d,pipeline->right,nullptr);
        if (pipeline->pipe)''')
            edit('Vulkan 1.1 native multiview enabled mask=3',
                 'Vulkan 1.1 multiview replay masks=1,2')
            if check=='1':
                return stereo_test.apply(source,0)
            if probe=='paired':
                from mrt import stamp
                return stamp(source,False)
    return source


if __name__=='__main__':
    for name in ('vulkan.cpp','shaders.py'):
        p=Path(name)
        subpasses=os.getenv('PACIFIC_VK_SUBPASS_REPLAY')=='1'
        spare=os.getenv('PACIFIC_VK_SPARE_REPLAY')=='1'
        probe=os.getenv('PACIFIC_VK_MRT_PROBE','')
        check=os.getenv('PACIFIC_VK_STEREO_TEST','0')
        Path("replay-"+name).write_text(apply(name,p.read_text(),subpasses,spare,probe,check))
