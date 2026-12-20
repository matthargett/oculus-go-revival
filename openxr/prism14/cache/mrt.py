# SPDX-License-Identifier: GPL-3.0-only
"""Instrument fenced, private client recordings on the Pixel A530 driver."""


def stamp(source, single):
    def edit(a,b):
        nonlocal source
        if source.count(a)!=1:
            raise ValueError('unexpected source at '+a)
        source=source.replace(a,b)
    if single:
        edit('Vulkan 1.1 native multiview enabled mask=3',
             'Vulkan 1.1 diagnostic replay mask=3')
    edit('#include "prism.h"', '#include "prism.h"\n#include "../cache/mrt.h"')
    edit('        if(!record(cmd,slot,indices))return false;', '''        if(slot==0 && !vk.valid[slot])mrt::mappings(true);
        if(!record(cmd,slot,indices))return false;
        if(slot==0 && !vk.valid[slot])mrt::mappings(false);''')
    edit('    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));','''    if(slot==0 && mrt::runs<3)mrt::inspect(false);
    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));
    if(slot==0 && mrt::runs<3) {
        VK(vkWaitForFences(d,1,fence,VK_TRUE,UINT64_MAX));
        mrt::inspect(true);
    }''')
    return source
