# SPDX-License-Identifier: GPL-3.0-only
"""Specialize Prism's angular sky, directional shadows and four-tap GI."""
from pathlib import Path
import os

GL_SKY = """    if (id==0. && hit.w>=24. && rd.y>.20*max(0.,-rd.z) &&
        abs(ro.y)<.05 && abs(ro.z)<.05) {
        vec2 k=max(vec2(0.),vec2(dot(rd,sun),dot(rd,blue)));
        k*=k;
        vec2 phase=.54+1.8*k*k;
        vec3 sky=env*exp(-.038*5.5)+.11*(amber*phase.x+ice*phase.y);
        return vec4(sqrt(sky/(1.+sky)),1.);
    }
"""

WG_SKY = """    if (id==0. && hit.t>=24. && rd.y>.20*max(0.,-rd.z) &&
        abs(ro.y)<.05 && abs(ro.z)<.05) {
        let k=max(vec2f(0.),vec2f(dot(rd,sun),dot(rd,blue)));
        let phase=.54+1.8*(k*k)*(k*k);
        let sky=env*exp(-.038*5.5)+.11*(amber*phase.x+ice*phase.y);
        return vec4f(sqrt(sky/(1.+sky)),1.);
    }
"""

def specialize(name, text):
    wg = name == 'prism.wgsl'

    def edit(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('unexpected shader at ' + old)
        text = text.replace(old, new)

    if name == 'bounce.glsl' or wg:
        # Keep opposite samples so the constant-slope terms cancel.
        view = 'v.eye' if wg else 'view'
        vec = 'vec2f' if wg else 'vec2'
        edit(f'horizon({view},at,stepUV*{vec}(.017,.003),.035*z,p.a)',
             f'horizon({view},at,stepUV*{vec}(.020,.008),.043*z,p.a)')
        edit(f'+horizon({view},at,stepUV*{vec}(-.013,.028),.062*z,p.a)\n'
             f'               +horizon({view},at,stepUV*{vec}(.034,.047),.116*z,p.a);',
             f'+horizon({view},at,stepUV*{vec}(-.017,.042),.091*z,p.a);')
        edit('bounce*=1.-smoothstep(.49,.68,p.a);',
             'bounce*=1.5*(1.-smoothstep(.49,.68,p.a));')
    if not wg and name != 'scene.glsl':
        return text

    # Cross(rd,l) spans the normal of the two rays. Normalize l and
    # compute the squared chord from this rejection term directly.
    real = 'let' if wg else 'float'
    vector = 'let' if wg else 'vec3'
    edit(f'    {real} miss = h*h-dot(axis,axis)*(radius*radius);',
         f'    {real} miss = h*h*invA-radius*radius;')
    edit(f'    {vector} closest = v-z*l-mid*perpendicular;\n'
         f'    {real} halfT = sqrt(max(0.,(radius*radius-dot(closest,closest))*invA));',
         f'    {real} halfT = sqrt(max(0.,-miss*invA));')
    # Near a parallel ray the determinant is too small to trust.
    # All four casters stay >1 m from the camera's light axis and
    # the ray sweeps at most .055 m transverse distance here.
    edit('max(limitZ-z,miss)>.0001', 'max(limitZ-z,miss)>.0001 || invA>10000.')
    # Normalize only the volume axis. Keep light intensity and the
    # original surface penumbra unchanged.
    edit(f'    {real} k = dot(rd,l);\n'
         f'    {vector} axis = cross(rd,l);\n'
         f'    {vector} perpendicular = rd-l*k;\n'
         f'    {real} invA = 1./max(.0001,1.-k*k);',
         f'    {vector} light = normalize(l);\n'
         f'    {real} k = dot(rd,light);\n'
         f'    {vector} axis = cross(rd,light);\n'
         f'    {vector} perpendicular = rd-light*k;\n'
         f'    {real} invA = 1./max(.000001,dot(axis,axis));')
    for i in range(4):
        edit(f'chord(c{i}-ro,l,axis', f'chord(c{i}-ro,light,axis')

    # Bound projected pyramid coverage before the four half-space clips.
    # A pyramid lies inside the 3.17*size sphere. Include the penumbra
    # margin along the light ray. The broad phase also tests expanded hits.
    key = ('fn ' if wg else 'float ') + 'pyramidShadow('
    i = text.index('\n',text.index(key))+1
    text = text[:i]+f"""    {real} z = dot(v,l);
    {real} reach = 4.2*size+.04+.26*max(z,0.);
    if (dot(v,v)-z*z/dot(l,l)>reach*reach) {{ return 0.; }}
""" + text[i:]

    # If no sphere can hit, skip the whole set. These bounds include
    # the 63.5 mm interocular offset and arbitrary tracked orientation.
    def guard(first, last, predicate):
        nonlocal text
        i = text.index(first)
        j = text.index('\n',text.index(last,i))
        group = text[i:j].replace('\n','\n    ')
        text = text[:i] + '    if (' + predicate + ') {\n    ' + group + '\n    }' + text[j:]

    guard('    if (overlaps(ro,rd,c0,', 'if (overlaps(ro,rd,c3,',
          'rd.y<.38*max(0.,-rd.z) || abs(ro.y)>.05 || abs(ro.z)>.05')
    guard('    '+('hit=' if wg else '')+'orb(ro,rd,o0,', 'orb(ro,rd,o2,',
          '(rd.y>=-.02 && rd.y<.44*max(0.,-rd.z)) || abs(ro.y)>.05 || abs(ro.z)>.05')

    # Fully lit upper sky. Keep the derivative before any nonuniform
    # return so neighboring reflected rays still have valid footprints.
    marker = '    let endT:f32=min(hit.t,5.5);' if wg else '    float endT = min(hit.w,5.5);'
    edit(marker, (WG_SKY if wg else GL_SKY)+marker)
    # Skip computing the secondary floor pattern when it is neutral.
    if wg:
        edit('        col=tile(p,fade*smoothstep(5.1,6.7,hit.t),span)*radiance*max(.26,occlusion);',
             '''        var base=vec3f(.20316,.25688,.30336);
        if (hit.t>5.1) { base=tile(p,fade*smoothstep(5.1,6.7,hit.t),span); }
        col=base*radiance*max(.26,occlusion);''')
    else:
        edit('        col=tile(p,fade*smoothstep(5.1,6.7,hit.w),span)*radiance*max(.26,occlusion);',
             '''        vec3 base=vec3(.20316,.25688,.30336);
        if (hit.w>5.1) base=tile(p,fade*smoothstep(5.1,6.7,hit.w),span);
        col=base*radiance*max(.26,occlusion);''')
    return text


if __name__ == '__main__':
    if os.getenv('XR_DETAIL') != '1':
        raise SystemExit('XR_BEAM_LOD=1 requires XR_DETAIL=1')
    for name in ('scene.glsl','bounce.glsl','prism.wgsl'):
        path = Path(name)
        path.write_text(specialize(name, path.read_text()))
