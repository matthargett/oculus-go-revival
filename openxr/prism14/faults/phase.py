# SPDX-License-Identifier: GPL-3.0-only
"""Generate copies with adjacent thread-local minor fault counts."""
from pathlib import Path
import sys


def instrument(source, warp):
    header = 'namespace wsi {' if warp else 'namespace prism {'
    if source.count(header) != 1:
        raise ValueError('missing or ambiguous namespace')
    source = source.replace(header, '#include "../faults/phase.h"\n\n' + header)
    start = source.index('bool begin(Frame &f)' if warp else 'bool draw(const Frame &f')
    head, source = source[:start], source[start:]
    if warp:
        a = source.index('} // namespace')
        b = source.index('bool dequeue(ANativeWindow *w)')
        middle = source[a:b]
        source = source[:a] + '/*outside*/\n' + source[b:]

    sites = {
        'vkWaitForFences(': ('Wait', 2 if warp else 1),
        'vkResetCommandBuffer(': ('Reset', 1),
        'vkBeginCommandBuffer(': ('Begin', 1),
        'vkCmdBeginRenderPass(': ('RpBegin', 1),
        'vkCmdBindPipeline(': ('Bind', 1),
        'vkCmdPushConstants(': ('Constants', 1),
        'vkCmdEndRenderPass(': ('RpEnd', 1),
        'vkEndCommandBuffer(': ('End', 1),
        'vkResetFences(': ('Fence', 1),
        'vkQueueSubmit(': ('Submit', 1),
    }
    if warp:
        sites.update({
            'VkResult r=vkAcquireNextImageKHR(': ('Acquire', 1),
            'auto &f=d.frames[d.cursor%3];': ('Enter', 2),
            'vkCmdBindVertexBuffers(': ('Vertices', 1),
            'vkCmdDrawIndexed(': ('Draw', 1),
            'if(!e || eye[0]!=eye[1])change(cmd,eye[e],Color,Read);': ('Transition', 1),
            'Capture::barrier(cmd,target.image,Color,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);': ('Epilogue', 1),
            'VkResult result=vkQueuePresentKHR(': ('Present', 1),
        })
        first = 'bool dequeue(ANativeWindow *w) {'
        last = 'if(result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR)'
    else:
        sites.update({
            'vk.CmdDraw(cmd,': ('Draw', 1),
            '0,0,nullptr,0,nullptr,1,&barrier);': ('Transition', 2),
        })
        first = 'auto slot=vk.frame++%count;'
        last = 'VK(vkQueueSubmit(vk.queue,1,&submit,*fence));'
    for token, n in [(first, 1), (last, 1)] + [(k, v[1]) for k,v in sites.items()]:
        if source.count(token) != n:
            raise ValueError('unexpected Vulkan source at '+token)

    out = [head]
    for line in source.splitlines():
        if warp and line == '/*outside*/':
            out.append(middle)
            continue
        out.append(line+'\n')
        if first in line:
            out.append('    faults.start();\n')
        for token, (stage, _) in sites.items():
            if token in line:
                indent = line[:len(line)-len(line.lstrip())]
                out.append(indent + 'faults.mark(FaultPhase::'+stage+');\n')
        if last in line:
            out.append('    faults.finish("'+('warp' if warp else 'scene')+'");\n')
    return ''.join(out)


if __name__ == '__main__':
    if sys.argv[1:] == ['warp']:
        Path('build/wsi-fault.cpp').write_text(instrument(Path('wsi.cpp').read_text(),True))
    elif sys.argv[1:] == ['scene']:
        Path('vulkan-fault.cpp').write_text(instrument(Path('vulkan.cpp').read_text(),False))
    else:
        raise SystemExit('Expected scene or warp')
