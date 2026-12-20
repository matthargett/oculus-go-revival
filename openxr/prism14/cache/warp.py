# SPDX-License-Identifier: GPL-3.0-only
"""Prepare private runtime source for replayable Android warp commands."""
from pathlib import Path

def apply(source):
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
    return source


def shader(source):
    key='layout(push_constant) uniform Warp'
    if source.count(key)!=1:
        raise ValueError('unexpected warp shader')
    return source.replace(key,'layout(std140,set=1,binding=0) uniform Warp')


if __name__=='__main__':
    out=Path('build/replay')
    out.mkdir(exist_ok=True)
    (out/'wsi.cpp').write_text(apply(Path('wsi.cpp').read_text()))
    (out/'warp.py').write_text(shader(Path('warp.py').read_text()))
