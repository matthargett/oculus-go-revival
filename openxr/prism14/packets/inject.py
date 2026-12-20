# SPDX-License-Identifier: GPL-3.0-only
"""Instrument scratch Prism sources on request, leaving ordinary builds alone."""
from pathlib import Path
import os
import sys

from pressure import configure


def edit(source, needle, extra):
    if source.count(needle) != 1:
        raise ValueError(f'unexpected Prism source at {needle!r}')
    return source.replace(needle, needle + extra)


def instrument(prism, vulkan, vsc='0'):
    if vsc not in ('0', '1'):
        raise ValueError('PACIFIC_PACKET_VSC must be 0 or 1')
    if "prism_packets::" in prism or "prism_packets::" in vulkan:
        raise ValueError("probe already present")
    include = f'\n#define PRISM_CAPTURE_VSC {vsc}\n#include "../packets/probe.h"'
    prism = edit(prism, '#include "prism.h"', include + """
#ifndef PRISM_VK
#include <GLES3/gl3.h>
#endif""")
    prism = edit(prism, '    bool open(ANativeActivity *activity) {',
                 '\n        prism_packets::arm(activity->internalDataPath);')
    prism = edit(prism, '        if (!draw(f,indices)) return false;', """
#ifndef PRISM_VK
        if (prism_packets::due()) {
            glFinish();
            prism_packets::snapshot();
        }
#endif""")
    vulkan = edit(vulkan, '#include "prism.h"', include)
    vulkan = edit(vulkan, '    VK(vkQueueSubmit(vk.queue,1,&submit,*fence));', """
    if (prism_packets::due()) {
        if (vkWaitForFences(d,1,fence,VK_TRUE,1000000000ULL)==VK_SUCCESS)
            prism_packets::snapshot();
        else LOG("XR_PACKET fence incomplete");
    }""")
    return prism, vulkan


if __name__ == '__main__':
    if sys.argv[1:] not in (['1'], ['pressure'], ['relief']) or Path.cwd().name != 'clients':
        sys.exit('expected a scratch clients directory and 1, pressure or relief')
    p, v, s = map(Path, ('prism.cpp', 'vulkan.cpp', 'shaders.py'))
    if any(f.is_symlink() for f in (p, v, s)):
        sys.exit('expected regular scratch files')
    prism, vulkan = instrument(p.read_text(), v.read_text(), os.getenv('PACIFIC_PACKET_VSC', '0'))
    if sys.argv[1] in ('pressure', 'relief'):
        s.write_text(configure(s.read_text(), relief=sys.argv[1] == 'relief'))
    p.write_text(prism)
    v.write_text(vulkan)
