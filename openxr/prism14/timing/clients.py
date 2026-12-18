# SPDX-License-Identifier: GPL-3.0-only
"""Generate only private copies of the timed native sources."""
from pathlib import Path
output = Path('profile')
output.mkdir(exist_ok=True)

def update(file,header,pairs):
    f=Path(file)
    s=f.read_text()
    for a,b in pairs:
        if s.count(a)!=1:raise SystemExit(f'need one {a!r} in {file}')
        s=s.replace(a,b)
    s=s.replace('namespace prism {','#include "../timing/'+header+'"\nnamespace prism {',1)
    (output/f).write_text(s)
update('vulkan.cpp','timestamp-vk.h',[
('    VkFenceCreateInfo fence{','    measure::timer.init(vk.binding);\n    VkFenceCreateInfo fence{'),
('    auto slot=vk.frame++%count;', '    measure::stats.start();\n    auto slot=vk.frame++%count;'),
('    VK(vkResetFences(d,1,fence));','    measure::timer.collect(d,slot);\n    VK(vkResetFences(d,1,fence));'),
('    VK(vkBeginCommandBuffer(cmd,&bi));','    VK(vkBeginCommandBuffer(cmd,&bi));\n    measure::timer.stamp(cmd,slot,0);'),
('        pass(i?vk.bounce:vk.scene, vk.stereo[i], inner, -1);','        pass(i?vk.bounce:vk.scene, vk.stereo[i], inner, -1);\n        measure::timer.stamp(cmd,slot,i+1);'),
('    VK(vkEndCommandBuffer(cmd));','    measure::timer.stamp(cmd,slot,3);\n    VK(vkEndCommandBuffer(cmd));'),
('    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));','    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));\n    measure::stats.finish();'),
('    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);','    measure::timer.close(d);\n    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);')])
update('gles.cpp','timestamp-gl.h',[
('bool draw(const Frame &f,const uint32_t indices[2]) {','bool draw(const Frame &f,const uint32_t indices[2]) {\n    measure::timer.start(3);'),
('    glBindFramebuffer(GL_FRAMEBUFFER,gl.stereo[1]);','    measure::timer.next(1);\n    glBindFramebuffer(GL_FRAMEBUFFER,gl.stereo[1]);'),
('    glUseProgram(gl.resolve);','    measure::timer.next(2);\n    glUseProgram(gl.resolve);'),
('    GLenum error=glGetError();','    measure::timer.stop();\n    GLenum error=glGetError();'),
('    glFinish();','    glFinish();\n    measure::timer.close();')])
update('renderer.cpp','timestamp-gl.h',[
('    stereo::mv.drawing=true;\n    queue.Submit(1,&cb);','    measure::timer.start(1);\n    stereo::mv.drawing=true;\n    queue.Submit(1,&cb);'),
('    stereo::mv.drawing=false;\n    wgpuInstanceProcessEvents','    stereo::mv.drawing=false;\n    measure::timer.stop();\n    wgpuInstanceProcessEvents'),
('    if(egl.context) glFinish();','    if(egl.context) { glFinish(); measure::timer.close(); }')])
