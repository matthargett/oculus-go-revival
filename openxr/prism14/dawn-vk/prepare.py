# SPDX-License-Identifier: GPL-3.0-only
"""Patch only the dedicated Dawn Vulkan build's scratch Prism loop."""
from pathlib import Path
import os
import sys


def prepare(source, mode, encode='0'):
    def change(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('unexpected Prism source at ' + old)
        source = source.replace(old, new)

    if mode not in ('1', 'verify'):
        raise ValueError('expected 1 or verify')
    if encode not in ('0', '1'):
        raise ValueError('PACIFIC_DAWN_ENCODE must be 0 or 1')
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
    if encode == '1':
        change('#include "../dawn-vk/held.h"',
               '#include "../dawn-vk/held.h"\n#include "../dawn-vk/encode.h"')
        change('        EyePair pair(eyes);', """        EyePair pair(eyes);
        auto commands=encodeFrame();
        if (!commands) return false;""")
        change('draw(f,pair.index)', 'drawEncoded(f,pair.index,std::move(commands))')
    return source


if __name__ == '__main__':
    path = Path('prism.cpp')
    if path.is_symlink() or path.resolve().parent.name != 'clients' or len(sys.argv) != 2:
        raise SystemExit('expected a scratch Prism client and build mode')
    header = Path('dawn-encode-mode.h')
    if header.is_symlink():
        raise SystemExit('expected a scratch Dawn mode header')
    encode = os.getenv('PACIFIC_DAWN_ENCODE', '0')
    source = prepare(path.read_text(), sys.argv[1], encode)
    header.write_text(f'#define PRISM_DAWN_ENCODE {encode}\n')
    path.write_text(source)
