# SPDX-License-Identifier: GPL-3.0-only
"""Patch only the dedicated Dawn Vulkan build's scratch Prism loop."""
from pathlib import Path
import sys


def prepare(source, mode):
    def change(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('unexpected Prism source at ' + old)
        source = source.replace(old, new)

    if mode not in ('1', 'verify'):
        raise ValueError('expected 1 or verify')
    if mode == 'verify':
        flags = 'swap.usageFlags=XR_SWAPCHAIN_USAGE_SAMPLED_BIT|XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT'
        change(flags + ';', flags + '|XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;')
    change('#include "prism.h"', '#include "prism.h"\n#include "../dawn-vk/held.h"')
    change('''        uint32_t indices[2];
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout=XR_INFINITE_DURATION;''', '        EyePair pair(eyes);')
    change('''            XR(xrAcquireSwapchainImage(eyes[i],nullptr,&indices[i]));
            XR(xrWaitSwapchainImage(eyes[i],&wait));
            if (indices[i]>=count) return false;
        }
        if (!draw(f,indices)) return false;
        for (auto eye:eyes) XR(xrReleaseSwapchainImage(eye,nullptr));''',
           '''            if (!pair.next()) return false;
        }
        if (!draw(f,pair.index) || !pair.release()) return false;''')
    change('                if (!render(end.displayTime,views,out)) return false;', '''                if (!render(end.displayTime,views,out)) {
                    auto rc=xrEndFrame(session,&end);
                    if (XR_FAILED(rc)) ERR("DVK failed discard %d",rc);
                    return false;
                }''')
    return source


if __name__ == '__main__':
    path = Path('prism.cpp')
    if path.is_symlink() or path.resolve().parent.name != 'clients' or len(sys.argv) != 2:
        raise SystemExit('expected a scratch Prism client and build mode')
    path.write_text(prepare(path.read_text(), sys.argv[1]))
