# SPDX-License-Identifier: GPL-3.0-only
"""Split a guarded multiview replay at a stereo pass boundary."""
from pathlib import Path
import sys

def apply(app, source, mode):
    if mode not in ('control', 'yield', 'profile', 'profile-control', 'profile-base'):
        raise ValueError('unknown split submission mode')
    def edit(old,new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('unexpected producer source at '+old)
        source=source.replace(old,new)
    if 'XR_STEREO_TEST mode=' not in source or 'multiview replay mask=7 eyes=1,2' not in source:
        raise ValueError('require a guarded spare-view build')
    if 'XR_RESOLVE_DIFF' in source:
        raise ValueError('resolve comparisons cannot use split command buffers')
    baseline=mode=='profile-base'
    if not baseline:
        anchor='        XR(xrCreateSession(instance,&sc,&session));'
        if app.count(anchor)!=1 or app.count('namespace prism {')!=1:
            raise ValueError('unexpected app session')
        app=app.replace('namespace prism {','namespace prism {\nvoid bindWarpYield(XrInstance,XrSession);')
        app=app.replace(anchor,anchor+'\n        bindWarpYield(instance,session);')
        edit('    VkCommandBuffer cmds[count];','''    VkCommandBuffer cmds[count],tail[count];
    XrSession session;
    XrResult (XRAPI_PTR *yield)(XrSession);
    uint32_t handed,skipped,errors;
    int64_t yielding,longest;''')
        edit('static bool verifyStereo();','''void bindWarpYield(XrInstance instance,XrSession session) {
    vk.session=session;
    PFN_xrVoidFunction proc=nullptr;
    const auto result=CONTROL?XR_ERROR_FUNCTION_UNSUPPORTED:
        xrGetInstanceProcAddr(instance,"xrYieldWarpPACIFIC",&proc);
    if (result==XR_SUCCESS && proc) vk.yield=reinterpret_cast<decltype(vk.yield)>(proc);
    LOG("XR_SPLIT mode=MODE proc=%d result=%d",!!vk.yield,int(result));
}
static int64_t nowNs() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return int64_t(t.tv_sec)*1000000000+t.tv_nsec;
}
static bool verifyStereo();'''.replace('CONTROL',str(mode in ('control','profile-control')).lower()).replace('MODE',mode))
        edit('    VK(vkAllocateCommandBuffers(d,&buffers,vk.cmds));','''    VK(vkAllocateCommandBuffers(d,&buffers,vk.cmds));
    VK(vkAllocateCommandBuffers(d,&buffers,vk.tail));''')
        edit('        // Discard both layers after previous resolve sampling has completed.', '''        // Split between the two multiview passes. The first pass's
        // shader-read barrier also covers later submissions on this queue.
        if (i==1) {
            VK(vkEndCommandBuffer(cmd));
            cmd=vk.tail[slot];
            VK(vkResetCommandBuffer(cmd,0));
            VK(vkBeginCommandBuffer(cmd,&bi));
        }
        // Discard both layers after previous resolve sampling has completed.''')
        # The hidden stereo test must exercise the same two submits and UBO
        # replays. There is no prior visible pair to yield to during startup.
        edit('        VK(vkQueueSubmit(vk.queue,1,&submit,fence));','''        VK(vkQueueSubmit(vk.queue,1,&submit,VK_NULL_HANDLE));
        submit.pCommandBuffers=&vk.tail[0];
        VK(vkQueueSubmit(vk.queue,1,&submit,fence));''')
        edit('    vk.readback.destroy(d);\n    clock_gettime','    VK(vkResetCommandBuffer(vk.tail[0],0));\n    vk.readback.destroy(d);\n    clock_gettime')
        edit('    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));','''    VK(vkQueueSubmit(vk.queue,1,&submit,VK_NULL_HANDLE));
    // The helper serializes host access to this queue. The runtime
    // retains both acquired images. Only the old pair can be presented.
    auto t0=nowNs();
    auto result=vk.yield?vk.yield(vk.session):XR_TIMEOUT_EXPIRED;
    auto elapsed=nowNs()-t0;
    // This fence also covers the preceding submission on this queue.
    // Same frame constants for all passes, both resolves in the tail.
    submit.pCommandBuffers=&vk.tail[slot];
    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));
    if (result==XR_SUCCESS) ++vk.handed;
    else if (result==XR_TIMEOUT_EXPIRED) ++vk.skipped;
    else {
        ++vk.errors;
        ERR("XR_SPLIT disabled result=%d",int(result));
        vk.yield=nullptr;
    }
    vk.yielding+=elapsed;
    if (elapsed>vk.longest) vk.longest=elapsed;
    if (vk.submissions%72==71) {
        LOG("XR_SPLIT frame=%u handoff=%u skip=%u err=%u mean_us=%lld max_us=%lld",
            vk.submissions+1,vk.handed,vk.skipped,vk.errors,
            (long long)(vk.yielding/72000),(long long)(vk.longest/1000));
        vk.handed=vk.skipped=vk.errors=0;
        vk.yielding=vk.longest=0;
    }''')
    if mode.startswith('profile'):
        edit('#include "prism.h"','#include "prism.h"\n#include "../timing/timestamp-vk.h"')
        edit('    VkFenceCreateInfo fence{','    measure::timer.init(vk.binding);\n    VkFenceCreateInfo fence{')
        edit('    auto pass=[&]', '    if (indices) measure::timer.stamp(cmd,slot,0);\n    auto pass=[&]')
        if baseline:
            anchor='        // Discard both layers after previous resolve sampling has completed.'
            edit(anchor, """        if (i==1 && indices) {
                measure::timer.stamp(cmd,slot,1);
                measure::timer.stamp(cmd,slot,2);
            }
"""+anchor)
        else:
            edit('            VK(vkEndCommandBuffer(cmd));','            if (indices) measure::timer.stamp(cmd,slot,1);\n            VK(vkEndCommandBuffer(cmd));')
            edit('            VK(vkBeginCommandBuffer(cmd,&bi));','            VK(vkBeginCommandBuffer(cmd,&bi));\n            if (indices) measure::timer.stamp(cmd,slot,2);')
        edit('    VK(vkEndCommandBuffer(cmd));\n    return true;', '    if (indices) measure::timer.stamp(cmd,slot,3);\n    VK(vkEndCommandBuffer(cmd));\n    return true;')
        edit('    uint32_t slot=indices[0];','    measure::stats.start();\n    uint32_t slot=indices[0];')
        edit('    if(!vk.valid[slot]', '    measure::timer.collect(d,slot);\n    if(!vk.valid[slot]')
        post='    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));'
        edit(post,post+'\n    measure::stats.finish();')
        edit('    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);','    measure::timer.close(d);\n    if (vk.pool) vkDestroyCommandPool(d,vk.pool,nullptr);')
    return app, source

if __name__=='__main__':
    app=Path('prism.cpp')
    vk=Path('replay-vulkan.cpp')
    a,b=apply(app.read_text(),vk.read_text(),sys.argv[1])
    Path('interleave-prism.cpp').write_text(a)
    Path('interleave-vulkan.cpp').write_text(b)
