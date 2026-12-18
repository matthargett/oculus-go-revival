# SPDX-License-Identifier: GPL-3.0-only
"""Generate only private copies of the timed native sources."""
from pathlib import Path
output = Path('build/profile')
output.mkdir(exist_ok=True)

def edit(file, pairs):
    f = output / file
    s = Path(file).read_text()
    for needle,replacement in pairs:
        if s.count(needle)!=1:raise SystemExit(f"expected one {needle!r} in {file}")
        s=s.replace(needle,replacement)
    f.write_text('#include "timing/xr-perf.h"\n'+s)

def bracket(text,stage):
    return (text,'{ xrtiming::Span measure(xrtiming::'+stage+'); '+text+' }')
edit('adapter.cpp',[
('return WaitFrame(h, info, state);','''xrtiming::begin();
    auto result=WaitFrame(h,info,state);
    xrtiming::afterWait();
    return result;'''),
('goEndFrame(XrSession h, const XrFrameEndInfo *info) {','goEndFrame(XrSession h, const XrFrameEndInfo *info) {\n    xrtiming::beforeEnd();'),
('XrResult r = EndFrame(h, info);','''XrResult r = EndFrame(h, info);
    xrtiming::stop(XR_SUCCEEDED(r) && info->layerCount && !pacificSubmitFailed(),info->displayTime);''')])
edit('display.cpp',[
('if(!eglMakeCurrent(s->display,s->surface,s->surface,s->context)) {','''{ xrtiming::Span measure(xrtiming::Bind);
    if(!eglMakeCurrent(s->display,s->surface,s->surface,s->context)) {'''),
('    int w=0,h=0;','    }\n    int w=0,h=0;'),
('bool ok=w>0 && h>0 && !glError && eglSwapBuffers(s->display,s->surface);','''bool ok=false;
    { xrtiming::Span measure(xrtiming::Present); ok=w>0 && h>0 && !glError && eglSwapBuffers(s->display,s->surface); }'''),
bracket('return eglMakeCurrent(s->display,draw,read,s->context) && ok;','Restore')])
edit('pose-client.h',[
('    pthread_mutex_lock(&mutex);\n    int64_t now=', '    xrtiming::Span measure(xrtiming::Motion);\n    pthread_mutex_lock(&mutex);\n    int64_t now=')])
edit('wsi.cpp',[
bracket('if(sc->owner[i]) CHECK(vkWaitForFences(d.vk,1,&sc->owner[i],VK_TRUE,TimeoutNs));','Eye'),
('bool begin(Frame &f) {','bool begin(Frame &f) {\n    xrtiming::Span measure(xrtiming::Fence);'),
('VkResult a=vkAcquireNextImageKHR(d.vk,s.chain,TimeoutNs,f.available,VK_NULL_HANDLE,&index);','''VkResult a;
    { xrtiming::Span measure(xrtiming::Acquire);
      a=vkAcquireNextImageKHR(d.vk,s.chain,TimeoutNs,f.available,VK_NULL_HANDLE,&index); }'''),
bracket('CHECK(vkQueueSubmit(d.queue,1,&si,f.fence));','Submit'),
('VkResult result=vkQueuePresentKHR(d.queue,&pi);','''VkResult result;
    { xrtiming::Span measure(xrtiming::Present); result=vkQueuePresentKHR(d.queue,&pi); }''')])
