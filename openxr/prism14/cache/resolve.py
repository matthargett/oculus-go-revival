# SPDX-License-Identifier: GPL-3.0-only
"""Move the affine floor ray transform out of the full-size fragment pass."""
from pathlib import Path
import sys


def apply(name,s,mode):
    if mode not in ('ray','pixel','both'):
        raise ValueError('unknown resolve mode')
    ray=mode in ('ray','both')
    pixel=mode in ('pixel','both')
    if name=='vulkan.cpp':
        old='count*3,VK_SHADER_STAGE_FRAGMENT_BIT'
        if s.count(old)!=1 or s.count('    LOG("Vulkan 1.1 ')!=1:
            raise ValueError('expected multiview replay')
        if ray:
            s=s.replace(old,old+'|VK_SHADER_STAGE_VERTEX_BIT')
        return s.replace('    LOG("Vulkan 1.1 ',f'    LOG("XR_EYEEFF mode={mode}");\n    LOG("Vulkan 1.1 ')
    if name!='shaders.py':
        raise ValueError('expected shader generator')
    flag="        for suffix, source in [('vert', vertex), ('frag', frag)]:"
    if s.count(flag)!=1:
        raise ValueError('unexpected shader generator')
    insert=''
    if ray:
        insert+="""        if not gl and stage=='resolve':
            source=Path('resolve.glsl').read_text()
            floor=source[:source.index('vec2 tileIntegral(')]
            assert 'vec3 floorRay(' in floor and 'return d+2.' in floor
            vertex=vertex.replace('void main(){',
                'layout(std140,set=1,binding=0) uniform Frame {'+fields+'};\\n'
                'layout(location=1) out vec3 interpRay;\\n'+floor+'void main(){')
            vertex=vertex.replace('gl_Position=vec4(uv*2.-1.,0.,1.);',
                'gl_Position=vec4(uv*2.-1.,0.,1.);interpRay=floorRay(uv,int(opts.w));')
            assert 'vec3 ray=floorRay(at,view);' in frag
            frag=frag.replace(floor, 'layout(location=1) in vec3 interpRay;\\n')
            frag=frag.replace('vec3 ray=floorRay(at,view);','vec3 ray=interpRay;')
"""
    if pixel:
        insert+="""        if not gl and stage=='resolve':
            vertex=vertex.replace('layout(location=0) out vec2 uv;', 'vec2 uv;')
            frag=frag.replace('layout(location=0) in vec2 uv;', '')
            frag=frag.replace('void main(){color=', 'void main(){vec2 uv=gl_FragCoord.xy*vec2(1./1280.,1./1440.);color=')
"""
    return s.replace(flag,insert+flag)


if __name__=='__main__':
    for name in ('vulkan.cpp','shaders.py'):
        p=Path('replay-'+name)
        p.write_text(apply(name,p.read_text(),sys.argv[1]))
