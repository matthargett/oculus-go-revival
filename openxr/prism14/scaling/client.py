# SPDX-License-Identifier: GPL-3.0-only
"""Pin Prism 14's eye size. Optionally scale the two internal passes uniformly."""
from pathlib import Path
import os
import re


def configure(source, option, output=None):
    def edit(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError(f'unexpected Prism source at {old!r}')
        source = source.replace(old, new)

    width = 1280
    if option:
        if not re.fullmatch('[0-9]{3,4}', option) or not 320 <= int(option) <= 1280 or int(option) % 16:
            raise ValueError('XR_RENDER_WIDTH must be a multiple of 16 in 320..1280')
        width = int(option)
    eye = 1280
    if output:
        # Both output axes must be multiples of 16 while preserving 8:9.
        if (not option or not re.fullmatch('[0-9]{3,4}', output)
                or not width <= int(output) <= 1280 or int(output) % 128):
            raise ValueError('XR_EYE_WIDTH requires XR_RENDER_WIDTH and must be a multiple of 128 '
                             'from XR_RENDER_WIDTH to 1280')
        eye = int(output)
    eye_height, height = eye * 9 // 8, width * 9 // 8
    # Quality::innerHeight follows the output aspect ratio. Its "ffr" argument
    # only sizes the two scratch passes. The shader flag below controls remapping.
    start = source.index('        char w[PROP_VALUE_MAX]')
    end = source.index('        Quality q;', start)
    source = (source[:start] +
              f'        const char *w="{eye}",*h="{eye_height}",*ffr="{width if option else 0}",*c="0";\n' +
              source[end:])
    edit('if (!quality(q,w,h,ffr,c))',
         f'if (!quality(q,w,h,ffr,c) || q.width!={eye} || q.inner!={width} || q.height!={eye_height} || '
         f'q.innerHeight!={height} || q.center!={int(width == eye)}.f)')
    if not option:
        return source

    edit('#include "prism.h"', '#include "prism.h"\n#include "../scaling/rate.h"')
    edit('    unsigned frames;', '    unsigned frames;\n    Rate rate;')
    edit('        XR(xrEndFrame(session,&end));',
         '        XR(xrEndFrame(session,&end));\n        rate.end(end.layerCount!=0);')
    edit('static float center;\n', '')
    edit(' center=q.center;', '')
    edit('f.opts[0]=float(inner)/width; f.opts[1]=float(innerHeight)/height; f.opts[2]=center;',
         'f.opts[0]=f.opts[1]=f.opts[2]=1.f; // Uniform sampling. No quadratic remap.')
    edit('width,inner!=width);', 'width,0);')
    edit('LOG("eye=%dx%d source=%dx%d center=%.3f",width,height,inner,innerHeight,center*inner/width);',
         'LOG("eye=%dx%d source=%dx%d mode=uniform samples=1 filter=linear",width,height,inner,innerHeight);')
    if os.getenv('XR_SHADOW_CULL') == '1':
        edit('lighting=dual ssgi=6 volume=analytic', 'lighting=dual ssgi=6 volume=analytic shadow_cull=1')
    if os.getenv('XR_DETAIL') == '1':
        if os.getenv('XR_SHADOW_CULL') != '1':
            raise ValueError('XR_DETAIL=1 requires XR_SHADOW_CULL=1')
        edit('lighting=dual ssgi=6 volume=analytic shadow_cull=1',
             'lighting=dual ssgi=6 volume=analytic shadow_cull=1 floor_detail=1')
    if os.getenv('XR_BEAM_LOD') == '1':
        if os.getenv('XR_DETAIL') != '1':
            raise ValueError('XR_BEAM_LOD=1 requires XR_DETAIL=1')
        edit('lighting=dual ssgi=6 volume=analytic shadow_cull=1 floor_detail=1',
             'lighting=dual ssgi=4 volume=analytic shadow_cull=1 floor_detail=1 beam_lod=1')
    return source


if __name__ == '__main__':
    path = Path('prism.cpp')
    path.write_text(configure(path.read_text(), os.getenv('XR_RENDER_WIDTH'), os.getenv('XR_EYE_WIDTH')))
