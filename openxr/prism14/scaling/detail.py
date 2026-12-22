# SPDX-License-Identifier: GPL-3.0-only
"""Decouple direct floor detail from the shared lighting and reflection pass."""
from pathlib import Path
import os

# The scene keeps its original depth encoding for SSGI. Its near ground receives
# neutral diffuse albedo. Identify it in bounce by comparing quantized range to
# the analytic plane, then reuse the otherwise constant alpha of that pass.
# A 6.7 m cutoff avoids the far-depth sentinel used to skip the GI gather.
GL_RAY = """vec3 floorRay(vec2 at, int view) {
#ifdef PRISM_VK
    at.y=1.-at.y;
#endif
    vec4 t=tanEye[view];
    vec3 d=vec3(mix(t.xz,t.yw,at),-1.);
    vec4 q=rot[view];
    vec3 r=cross(q.xyz,d);
    return d+2.*(q.w*r+cross(q.xyz,r));
}
"""

GL_TAG = """    vec3 ray=normalize(floorRay(at,view));
    float floorY=-1.32-eye[view].y;
    float onPlane=1.-step(.0201*abs(ray.y)+.0002,abs(p.a*10.*ray.y-floorY));
    float coverage=onPlane*(1.-smoothstep(.51,.67,p.a));
    return vec4(sqrt(lit),coverage);"""

WG_TAG = """    let t=u.tanEye[v.eye];
    let ray=normalize(rotate(u.rot[v.eye],vec3f(mix(t.xz,t.yw,at),-1.)));
    let floorY= -1.32-u.eye[v.eye].y;
    let onPlane=1.-step(.0201*abs(ray.y)+.0002,abs(p.a*10.*ray.y-floorY));
    let coverage=onPlane*(1.-smoothstep(.51,.67,p.a));
    return vec4f(sqrt(lit),coverage);"""

# Work in radiance space. If D is direct light and F is fog, the lighting
# pass encodes L = D * mean + F as sqrt(L/(1+L)). Replace only its diffuse
# albedo. The isotropic component of the analytical volume approximates F.
# Compute all derivatives before the branch. Untagged pixels do one sample.
GL_RESOLVE = """vec4 resolve(vec2 at) {
    int view=int(opts.w);
    vec4 p=texture(scene,vec3(at,opts.w));
    vec3 ray=floorRay(at,view);
    vec3 o=eye[view].xyz;
    vec3 point=o+ray*((-1.32-o.y)/min(-.04,ray.y));
    vec2 span=max(vec2(.0001),1.45*fwidth(point.xz));
    if (p.a<.002) return vec4(p.rgb,1.);
    vec3 ratio=tile(point,1.,span)/vec3(.20316,.25688,.30336);
    vec3 c=p.rgb*p.rgb;
    float z=min(5.5,length(point-o));
    vec3 fog=vec3(.020412,.013392,.021762)*z;
    vec3 energy=c+p.a*(ratio-1.)*max(vec3(0.),c-fog*(1.-c));
    return vec4(sqrt(energy/(1.-c+energy)),1.);
}
"""

# The final pass has one bind group per eye. Only the two multiview
# passes need the flat eye varying, which costs an LDLV on A530.
WG_RESOLVE = """@fragment fn resolve(@location(0) uv:vec2f) -> @location(0) vec4f {
    let view=u32(u.opts.w);
    let p=textureSample(scene,linearFilter,uv,i32(view));
    let t=u.tanEye[view];
    let ray=rotate(u.rot[view],vec3f(mix(t.xz,t.yw,uv),-1.));
    let o=u.eye[view].xyz;
    let point=o+ray*((ground-o.y)/min(-.04,ray.y));
    let span=max(vec2f(.0001),1.45*fwidth(point.xz));
    if (p.a<.002) { return vec4f(p.rgb,1.); }
    let ratio=tile(point,1.,span)/vec3f(.20316,.25688,.30336);
    let c=p.rgb*p.rgb;
    let z=min(5.5,length(point-o));
    let fog=vec3f(.020412,.013392,.021762)*z;
    let energy=c+p.a*(ratio-1.)*max(vec3f(0.),c-fog*(1.-c));
    return vec4f(sqrt(energy/(1.-c+energy)),1.);
}
"""

def apply(name, text, tile=None):
    def edit(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('unexpected detail source in ' + name + ' at ' + old)
        text = text.replace(old, new)

    wg = name == 'prism.wgsl'
    if name == 'gles.cpp':
        for program in ('bounce', 'resolve'):
            key = f'    glUseProgram(gl.{program});'
            edit(key, key + f"""
    glUniform4fv(glGetUniformLocation(gl.{program},"eye"),2,&f.eye[0][0]);
    glUniform4fv(glGetUniformLocation(gl.{program},"rot"),2,&f.rot[0][0]);""")
    if wg or name == 'scene.glsl':
        # Only the directly visible floor is neutralized. Keep tile() on reflected rays.
        distance = 'hit.t' if wg else 'hit.w'
        edit('tile(p,fade,span)', f'tile(p,fade*smoothstep(5.1,6.7,{distance}),span)')
    if wg or name == 'bounce.glsl':
        typ = 'vec4f' if wg else 'vec4'
        edit('return '+typ+'(p.rgb,1.);', 'return '+typ+'(p.rgb,0.);')
        edit('    return '+typ+'(sqrt(lit),1.);', WG_TAG if wg else GL_TAG)
        if not wg:
            text = GL_RAY + text
    if wg:
        text = text[:text.index('@fragment fn resolve(')] + WG_RESOLVE
    if name == 'resolve.glsl':
        text = GL_RAY + tile + GL_RESOLVE
    return text


def gl_tile(scene):
    return scene[scene.index('vec2 tileIntegral('):scene.index('// Night pavilion.')]


if __name__ == '__main__':
    if not os.getenv('XR_RENDER_WIDTH') or os.getenv('XR_SHADOW_CULL') != '1':
        raise SystemExit('XR_DETAIL=1 requires XR_RENDER_WIDTH and XR_SHADOW_CULL=1')
    tile = gl_tile(Path('scene.glsl').read_text())
    for name in ['gles.cpp','scene.glsl','bounce.glsl','resolve.glsl','prism.wgsl']:
        path=Path(name)
        path.write_text(apply(name, path.read_text(), tile))
