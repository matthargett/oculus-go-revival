# SPDX-License-Identifier: GPL-3.0-only
"""Specialize only the uniform render profile, keeping the original inputs pinned."""
from pathlib import Path
import os
import re

# The cylinder axis is l and its base is at v relative to the eye.
# cross(rd,l) is perpendicular to both lines. Its dot with the closest
# difference vector is thus dot(axis,v), independent of ray parameters.
# Reject only strict misses, then use the original chord and cap clips.
GLSL = """float chord(vec3 v, vec3 l, vec3 axis, vec3 perpendicular, float invA,
            float invK, float limitZ, float endT, float radius) {
    float z = dot(v,l);
    float h = dot(axis,v);
    float miss = h*h-dot(axis,axis)*(radius*radius);
    if (max(limitZ-z,miss)>.0001) return 0.;
    float mid = dot(v,perpendicular)*invA;
    vec3 closest = v-z*l-mid*perpendicular;
    float halfT = sqrt(max(0.,(radius*radius-dot(closest,closest))*invA));
    float cap = z*invK;
    float lo = max(mid-halfT,invK<0. ? max(0.,cap) : 0.);
    float hi = min(mid+halfT,invK<0. ? endT : min(endT,cap));
    return max(0.,hi-lo);
}
"""
WGSL = """fn chord(v:vec3f, l:vec3f, axis:vec3f, perpendicular:vec3f, invA:f32,
            invK:f32, limitZ:f32, endT:f32, radius:f32) -> f32 {
    let z = dot(v,l);
    let h = dot(axis,v);
    let miss = h*h-dot(axis,axis)*(radius*radius);
    if (max(limitZ-z,miss)>.0001) { return 0.; }
    let mid = dot(v,perpendicular)*invA;
    let closest = v-z*l-mid*perpendicular;
    let halfT = sqrt(max(0.,(radius*radius-dot(closest,closest))*invA));
    let cap = z*invK;
    let lo = max(mid-halfT,select(0.,max(0.,cap),invK<0.));
    let hi = min(mid+halfT,select(min(endT,cap),endT,invK<0.));
    return max(0.,hi-lo);
}
"""

def specialize(name, text):
    wg = name == 'prism.wgsl'
    # The private client generator enforces opts.xyz == 1.
    text, count = re.subn(r'    if \((?:u\.)?opts.x<1\.\) \{.*?\n    \}\n', '', text, flags=re.S)
    if count != (3 if wg else 1):
        raise ValueError('unexpected uniform branch count in ' + name)
    if name not in ('scene.glsl', 'prism.wgsl'):
        return text

    def edit(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('unexpected shader at ' + old)
        text = text.replace(old, new)

    if wg:
        # Dawn derives the bounce bind group layout from accessed resources.
        # Preserve the real frame uniform at binding 0. The profile sets xy=1.
        edit('    var deriv=vec2f(1.);\n    // Invert', '    let deriv=u.opts.xy;\n    // Invert')
    fn = 'fn ' if wg else 'float '
    start = text.index(fn+'chord(')
    end = text.index(fn+'ballShadow(')
    text = text[:start] + (WGSL if wg else GLSL) + text[end:]
    real = 'let' if wg else 'float'
    vector = 'let' if wg else 'vec3'
    lost = 'let lost:f32=' if wg else 'float lost='
    divisor = 'select(max(.0001,k),min(-.0001,k),k<0.)' if wg else '(k<0. ? min(-.0001,k) : max(.0001,k))'
    edit('    '+lost, f"""    {real} k = dot(rd,l);
    {vector} axis = cross(rd,l);
    {vector} perpendicular = rd-l*k;
    {real} invA = 1./max(.0001,1.-k*k);
    {real} invK = 1./{divisor};
    {real} limitZ = min(-.0001,k)*endT;
    {lost}""")
    for i in range(4):
        edit(f'chord(c{i}-ro,rd,l,endT,', f'chord(c{i}-ro,l,axis,perpendicular,invA,invK,limitZ,endT,')
    edit('pow(max(0.,dot(rd,l)),4.)', 'pow(max(0.,k),4.)')
    # Casting surfaces facing away from a light have zero diffuse response.
    # Keep computing specular and scattering regardless of this branch.
    edit('if (surface.z > -7.', 'if (dot(normal,l)>0. && surface.z > -7.')
    # A possible box hit has |cross(p,d)| no larger than the norm
    # of its three absolute supports plus the soft edge. Bounds for the
    # reference tilt and lights, including rounding, are in test-shadow.cpp.
    z = '    let z:f32=dot(v,l);' if wg else '    float z = dot(v,l);'
    pen = '    let pen:f32=.012+.095*max(0.,z-b);' if wg else '    float pen = .012+.095*max(0.,z-b);'
    edit(z+'\n'+pen+'\n', '')
    i = text.index('\n', text.index(fn+'boxShadow(')) + 1
    text = text[:i] + z + '\n' + pen + f"""
    {real} reach = 2.02*b + 1.44*pen;
    {real} d2 = dot(v,v)-z*z/dot(l,l);
    if (max(-z,d2-reach*reach)>.0001) {{ return 0.; }}
""" + text[i:]
    return text


if __name__ == '__main__':
    if not os.getenv('XR_RENDER_WIDTH'):
        raise SystemExit('XR_SHADOW_CULL requires XR_RENDER_WIDTH')
    for name in ('scene.glsl', 'bounce.glsl', 'resolve.glsl', 'prism.wgsl'):
        path = Path(name)
        path.write_text(specialize(name, path.read_text()))
