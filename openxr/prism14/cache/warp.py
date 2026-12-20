# SPDX-License-Identifier: GPL-3.0-only
"""Prepare private runtime source for replayable Android warp commands."""
from pathlib import Path
import os

def apply(source, uniforms=False, fast=False):
    def edit(old,new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('unexpected source at '+old)
        source=source.replace(old,new)
    edit('#include "audit.h"', '''#include "audit.h"
#include "cache/uniforms.h"
#if !defined(PACIFIC_WARP) || defined(PACIFIC_WARP_AUDIT)
#error Command replay needs Pacific warp without readback
#endif''')
    edit('struct Device {', '''struct Replay {
    VkCommandBuffer cmd;
    VkDescriptorSet eye[2];
    VkImageView view[2];
    VkFence owner;
    uint64_t serial;
    bool valid;
};
constexpr uint32_t replayCount=MaxImages*EyeBuffers;
struct Device {
    Replay replay[replayCount];
    uint32_t recorded;
    RenderUniforms uniforms;''')
    edit('VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,6};',
         'VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2*replayCount};')
    edit('pi.maxSets=6;', 'pi.maxSets=2*replayCount;')
    edit('    VkPushConstantRange push{stage,0,sizeof(Params)};', '''    if(!d.uniforms.init(go_vk::physical,d.vk,2*replayCount,stage))return false;
    VkDescriptorSetLayout sets[]={d.dsl,d.uniforms.layout};''')
    edit('''    layout.setLayoutCount=1;layout.pSetLayouts=&d.dsl;
    layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;''',
         '''    layout.setLayoutCount=2;layout.pSetLayouts=sets;''')
    edit('''        VkDescriptorSetLayout layouts[2]={d.dsl,d.dsl};
        VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ds.descriptorPool=d.descriptors;ds.descriptorSetCount=2;ds.pSetLayouts=layouts;
        CHECK(vkAllocateDescriptorSets(d.vk,&ds,f.eye));''','')
    edit('''bool submit(Frame &f,VkSemaphore ready) {
    CHECK(vkEndCommandBuffer(f.cmd));''','''bool submit(Frame &f,VkSemaphore ready,VkCommandBuffer replay=VK_NULL_HANDLE) {
    if(!replay)CHECK(vkEndCommandBuffer(f.cmd));''')
    edit('si.pCommandBuffers=&f.cmd;', 'si.pCommandBuffers=replay?&replay:&f.cmd;')
    for reason in ['only while dismantling the Android surface','application and compositor own views until now']:
        k='    vkDeviceWaitIdle(d.vk); // '+reason
        edit(k,k+'\n    for(auto &r:d.replay){r.owner=VK_NULL_HANDLE;r.valid=false;}')
    k='    vkDestroyPipelineLayout(d.vk,d.layout,nullptr);'
    edit(k,k+'\n    d.uniforms.destroy(d.vk);')
    k='bool compose(ANativeWindow *w,const HxComposeView *v) {'
    edit(k,'#include "cache/warp-record.h"\n'+k)
    edit('''    if(!begin(f))return false;
    uint32_t index=0;''','''    CHECK(vkWaitForFences(d.vk,1,&f.fence,VK_TRUE,TimeoutNs));
    uint32_t index=0;''')
    a=source.index('    auto &target=s.images[index];',source.index(k))
    b=source.index('    for(int e=0;e<2;++e) {\n        v[e].swapchain->owner',a)
    source=source[:a]+'''    if(!replaySubmit(f,index,v))return false;
    auto &target=s.images[index];
'''+source[b:]
    edit('    if(inspect && !capture.read(f.fence)) ERR("XR_RGB Vulkan readback failed");\n','')
    if uniforms:
        edit('2*replayCount,stage)', '2*replayCount,stage|VK_SHADER_STAGE_FRAGMENT_BIT)')
        source='#define PACIFIC_WARP_UNIFORMS 1\n'+source
        if fast:
            source='#define PACIFIC_UNIFORM_PROJECTION 1\n'+source
    return source


def shader(source, uniforms=False):
    def edit(old, new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('unexpected warp shader at '+old)
        source=source.replace(old,new)

    edit('layout(push_constant) uniform Warp', 'layout(std140,set=1,binding=0) uniform Warp')
    if not uniforms:
        return source

    # Only Vulkan drops the two flat varyings. Keep the existing GLES source
    # and assemble matching std140 blocks on both Vulkan stages.
    edit("        layout = f'layout(location={i}) ' if vulkan else ''",
         """        if vulkan and name == 'crop':
            break
        layout = f'layout(location={i}) ' if vulkan else ''""")
    edit("    code.append(layout+'flat '+('out' if vertex else 'in')+' float light;')",
         """    if vulkan:
        code.append('layout(std140,set=1,binding=0) uniform Warp { vec4 crop; vec4 q; int turn; float light; };')
    else:
        code.append(layout+'flat '+('out' if vertex else 'in')+' float light;')""")
    edit('#ifdef GO_VK\nlayout(std140,set=1,binding=0) uniform Warp { vec4 uv; vec4 q; int turn; float gain; };\n#else', '#ifndef GO_VK')
    for assignment in ('light = gain;', 'crop = vec4(uv.xy + 0.5*uv.zw, 0.5*uv.zw);'):
        edit(assignment, '#ifndef GO_VK\n    '+assignment+'\n#endif')
    if 'GO_FAST_WARP' in source:
        k='if(dot(q.xyz, q.xyz) <= 0.000036 && all(equal(uv,vec4(0.,0.,1.,1.)))) {'
        edit(k, '#ifdef GO_VK\n    if(crop.z < 0.) {\n#else\n    '+k+'\n#endif')
        edit('crop.z = -1.0;', '#ifndef GO_VK\n        crop.z = -1.0;\n#endif')
    return source


if __name__=='__main__':
    out=Path('build/replay')
    out.mkdir(exist_ok=True)
    lens=Path('warp.py').read_text()
    uniforms=os.environ.get('PACIFIC_WARP_UNIFORMS')=='1'
    fast='GO_FAST_WARP' in lens and os.environ.get('PACIFIC_FAST_WARP')=='1'
    (out/'wsi.cpp').write_text(apply(Path('wsi.cpp').read_text(),uniforms,fast))
    (out/'warp.py').write_text(shader(lens,uniforms))
