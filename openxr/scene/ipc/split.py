# SPDX-License-Identifier: GPL-3.0-only
"""Let native Prism draw its two shading passes in pieces, to test how the GPU yields.

Gate 13 measured, with an off-screen load of fixed size, that the compositor gets the GPU
within 1.4 ms when the load is eight render passes and waits up to 8 ms when it is one.
This gives Prism the same shapes. The pixels do not change.

build.sh applies this to its scratch copies when PRISM_SPLIT=1 is set. The build then
reads two more launch extras and logs "PrismSplit split=N mode=M":
  --ei split N       1..64 pieces per shading pass (default 1: one piece, as before)
  --ei splitmode M   0  N render passes, each limited to one horizontal strip
                     1  one render pass, N draws, each scissored to a strip
                     2  as 1, with a timestamp query written between the draws
The two small resolve passes are never split. Without PRISM_SPLIT the pinned build is
unchanged. Every edit must match its source exactly once.

  python3 split.py settings.h vulkan.cpp     rewrite the scratch copies in place
"""
from pathlib import Path
import sys


def edit(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'unexpected Prism source at {old!r}')
    return text.replace(old, new)


def settings(text):
    text = edit(text, 'extern bool inspectEyes;\n', 'extern bool inspectEyes;\nextern int split, splitMode;\n')
    return edit(text, '    inspectEyes=check;\n', '''    inspectEyes=check;
    split=read("split",nullptr,1);
    splitMode=read("splitmode",nullptr,0);
    if (env->ExceptionCheck() || split<1 || split>64 || splitMode<0 || splitMode>2) return false;
    LOG("PrismSplit split=%d mode=%d",split,splitMode);
''')


def vulkan(text):
    text = edit(text, 'F(CmdDraw) F(DeviceWaitIdle)',
                'F(CmdDraw) F(DeviceWaitIdle) \\\n    F(CmdSetScissor) F(CmdWriteTimestamp) F(CreateQueryPool) F(DestroyQueryPool) F(CmdResetQueryPool)')
    text = edit(text, '#include "capture.h"\nnamespace prism {\n',
                '#include "capture.h"\nnamespace prism {\nint split=1, splitMode=0;\n')
    text = edit(text, '    uint32_t frame;\n    VkPipelineLayout layout;\n',
                '    uint32_t frame;\n    VkQueryPool stamps;\n    VkPipelineLayout layout;\n')
    text = edit(text, '    ci.renderPass=p.pass;\n', '''    VkDynamicState dynamicScissor=VK_DYNAMIC_STATE_SCISSOR;
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount=1;
    dynamic.pDynamicStates=&dynamicScissor;
    ci.pDynamicState=&dynamic;
    ci.renderPass=p.pass;
''')
    text = edit(text, '    if (inspectEyes && !readback.init(vk.binding.physicalDevice,d)) return false;\n',
                '''    if (inspectEyes && !readback.init(vk.binding.physicalDevice,d)) return false;
    if (splitMode==2) {
        VkQueryPoolCreateInfo stamps{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        stamps.queryType=VK_QUERY_TYPE_TIMESTAMP;
        stamps.queryCount=stampCount;
        VK(vk.CreateQueryPool(d,&stamps,nullptr,&vk.stamps));
    }
''')
    text = edit(text, 'struct Target {\n', '// Two shading passes, up to 63 gaps each, two views per write under multiview.\nconstexpr uint32_t stampCount=256;\nstruct Target {\n')
    text = edit(text, '    readback.close(d);\n', '    readback.close(d);\n    if (vk.stamps) vk.DestroyQueryPool(d,vk.stamps,nullptr);\n')
    old_begin = '''        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=p.pass;
        begin.framebuffer=target.fb;
        begin.renderArea.extent={size,uint32_t(eye<0?innerHeight:height)};
        vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
'''
    new_begin = '''        const uint32_t tall=uint32_t(eye<0?innerHeight:height);
        const int pieces=eye<0?split:1;
        const int passes=splitMode==0?pieces:1, draws=splitMode==0?1:pieces;
        for (int k=0;k<passes;++k) {
        const uint32_t top=uint32_t(uint64_t(tall)*k/passes), bottom=uint32_t(uint64_t(tall)*(k+1)/passes);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=p.pass;
        begin.framebuffer=target.fb;
        begin.renderArea={{0,int32_t(top)},{size,bottom-top}};
        vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
'''
    text = edit(text, old_begin, new_begin)
    old_draw = '''        vk.CmdDraw(cmd,3,1,0,0);
        vkCmdEndRenderPass(cmd);
    };
'''
    new_draw = '''        for (int j=0;j<draws;++j) {
            const uint32_t a=top+uint32_t(uint64_t(bottom-top)*j/draws), b=top+uint32_t(uint64_t(bottom-top)*(j+1)/draws);
            VkRect2D strip{{0,int32_t(a)},{size,b-a}};
            vk.CmdSetScissor(cmd,0,1,&strip);
            vk.CmdDraw(cmd,3,1,0,0);
            if (splitMode==2 && j+1<draws) { vk.CmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,vk.stamps,stamp); stamp+=2; }
        }
        vkCmdEndRenderPass(cmd);
        }
    };
'''
    text = edit(text, old_draw, new_draw)
    return edit(text, '    auto pass=[&](Pipeline p,Target target,uint32_t size,int eye) {\n',
                '''    uint32_t stamp=0;
    if (splitMode==2) vk.CmdResetQueryPool(cmd,vk.stamps,0,stampCount);
    auto pass=[&](Pipeline p,Target target,uint32_t size,int eye) {
''')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    for arg, fn in zip(sys.argv[1:], (settings, vulkan)):
        path = Path(arg)
        path.write_text(fn(path.read_text()))
    print('Prism split extras enabled:', *sys.argv[1:])
