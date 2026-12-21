#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Emit equivalent GLES 3 / Vulkan 1 optics shaders into a C++ header."""

import argparse
import os
import math
from pathlib import Path
import struct
import subprocess
import tempfile

VERT = """
layout(location=0) in vec2 pos;
layout(location=1) in vec2 red;
layout(location=2) in vec2 green;
layout(location=3) in vec2 blue;
#ifdef GO_VK
layout(push_constant) uniform Warp { vec4 uv; vec4 q; int turn; float gain; };
#else
uniform vec4 uv;
uniform vec4 q;
uniform int turn;
uniform float gain;
#endif

// Pacific tangent pairs and pos both point down the display. OpenXR points
// up and forward is -Z. q = inverse(renderOrientation) * lateOrientation.
vec3 reproject(vec2 t) {
    vec3 ray = vec3(t.x, -t.y, -1.0);
    vec3 twice = 2.0 * cross(q.xyz, ray);
    ray += q.w * twice + cross(q.xyz, twice);
#ifdef GO_VK
    ray.y = -ray.y;
#endif
    return vec3(ray.xy, -ray.z);
}

void main() {
    vec2 p = turn != 0 ? vec2(1.0-pos.y, pos.x) : pos;
#ifndef GO_VK
    p.y = 1.0-p.y;
#endif
    gl_Position = vec4(2.0*p-1.0, 0.0, 1.0);
    light = gain;
    r = reproject(red);
    g = reproject(green);
    b = reproject(blue);
    // Maps [-1,1] to the requested sub-image on a 90 x 90 degree view.
    crop = vec4(uv.xy + 0.5*uv.zw, 0.5*uv.zw);
#ifdef GO_FAST_WARP
    // Perspective interpolation weights are proportional to 1 / clip.w.
    // Green is exact, with bounded red/blue residuals for tiny rotations.
    // Negative crop.z is a uniform flag. Source width is always positive.
    if(dot(q.xyz, q.xyz) <= 0.000036 && all(equal(uv,vec4(0.,0.,1.,1.)))) {
        gl_Position /= g.z;
        r = vec3(r.xy / r.z, 1.0);
        g = vec3(g.xy / g.z, 1.0);
        b = vec3(b.xy / b.z, 1.0);
        crop.z = -1.0;
    }
#endif
}
"""

FRAG = """
#ifdef GO_VK
layout(set=0, binding=0) uniform sampler2D src;
#else
uniform highp sampler2D src;
#endif
layout(location=0) out vec4 color;

#ifdef GO_SRGB
// Sampling GL_SRGB8_ALPHA8 already decodes to linear. Apply the transfer
// function only once, after interpolation and fading, on a linear window.
uniform bool encode;
vec3 encodeOutput(vec3 c) {
    if (!encode) return c;
    vec3 safe = clamp(c, 0.0, 1.0);
    return mix(12.92 * safe, 1.055 * pow(safe, vec3(1.0/2.4)) - 0.055,
               greaterThan(safe, vec3(0.0031308)));
}
#endif

#ifdef GO_DIRECT_GL
uniform bool straight;
#endif
vec3 sourceRGB(vec2 coord) {
    vec4 sampleColor=textureLod(src,coord,0.0);
#ifdef GO_DIRECT_GL
    // For a single projection on opaque black, premultiplied RGB
    // already equals the result. Multiply straight alpha in linear
    // space separately for each chromatic sample, before output encoding.
    if(straight)sampleColor.rgb*=sampleColor.a;
#endif
    return sampleColor.rgb;
}

// Preserve perspective across a triangle by interpolating the rays before
// dividing. Clamp to texel centers even when two eyes share one texture.
vec3 fetchRay(vec3 ray, vec2 extent) {
    vec2 p = ray.xy / max(ray.z, 0.00001);
    vec2 coords = crop.xy + clamp(p*crop.zw, -extent, extent);
    float valid = step(max(abs(ray.x), abs(ray.y)), ray.z);
    return sourceRGB(coords) * valid;
}

#ifdef GO_FAST_WARP
// Both full-eye samplers already clamp to the first and last texel.
vec3 fetchProjected(vec2 p) {
    float valid = step(max(abs(p.x),abs(p.y)), 1.0);
    return sourceRGB(0.5 + 0.5*p) * valid;
}
#endif

void main() {
#ifdef GO_FAST_WARP
    if (crop.z < 0.) {
        // If each ray independently fails the same unit-square test as
        // fetchProjected, the result is opaque black for all three channels.
        vec2 ar=abs(r.xy), ag=abs(g.xy), ab=abs(b.xy);
        if (min(max(ar.x,ar.y),min(max(ag.x,ag.y),max(ab.x,ab.y))) > 1.0) {
            color = vec4(0.0,0.0,0.0,1.0);
            return;
        }
        color = vec4(light * vec3(fetchProjected(r.xy).r, fetchProjected(g.xy).g,
                                   fetchProjected(b.xy).b), 1.0);
#ifdef GO_SRGB
        color.rgb = encodeOutput(color.rgb);
#endif
        return;
    }
#endif
    vec2 extent = max(vec2(0.0), abs(crop.zw) - 0.5/vec2(textureSize(src, 0)));
    color = vec4(fetchRay(r, extent).r, fetchRay(g, extent).g,
                 fetchRay(b, extent).b, 1.0);
    color.rgb *= light;
#ifdef GO_SRGB
    color.rgb = encodeOutput(color.rgb);
#endif
}
"""


def validate_fast_mesh(data):
    # Limit the approximation to measured mesh geometry. Larger gradients
    # can still be rendered by the standard exact build.
    import lens
    eyes, indices = lens.lattice(data)
    for eye in eyes:
        for i in range(0, len(indices), 3):
            tri = [eye[indices[i+k]] for k in range(3)]
            for c in (2, 4, 6):
                xy = [v[c:c+2] for v in tri]
                delta = [(v[c]-v[4],v[c+1]-v[5]) for v in tri]
                if (max(math.hypot(*a) for a in xy)>4.6 or
                    max(math.dist(a,b) for a in xy for b in xy)>.93 or
                    max(math.hypot(*a) for a in delta)>.10 or
                    max(math.dist(a,b) for a in delta for b in delta)>.023):
                    raise ValueError('mesh outside fast projection bounds, use PACIFIC_FAST_WARP=0')


def shader(vulkan, vertex, fast=False):
    code = ['#version 450\n#define GO_VK 1' if vulkan else
            '#version 300 es\nprecision highp float;\nprecision highp int;']
    if not vulkan and not vertex and os.environ.get('PACIFIC_GL_SRGB')=='1':
        code.append('#define GO_SRGB 1')
    if not vulkan and not vertex and os.environ.get('PACIFIC_DIRECT_GL')=='1':
        code.append('#define GO_DIRECT_GL 1')
    if fast:
        code.append('#define GO_FAST_WARP 1')
    for i, name in enumerate(('r', 'g', 'b', 'crop')):
        layout = f'layout(location={i}) ' if vulkan else ''
        flat = 'flat ' if i == 3 else ''
        io = 'out' if vertex else 'in'
        code.append(f'{layout}{flat}{io} vec{4 if i == 3 else 3} {name};')
    layout='layout(location=4) ' if vulkan else ''
    code.append(layout+'flat '+('out' if vertex else 'in')+' float light;')
    code.append(VERT if vertex else FRAG)
    return '\n'.join(code)


def build(tools, tmp, fast=False):
    out = ['#pragma once', '#include <stdint.h>', 'namespace optics {']
    for stage in ('vert', 'frag'):
        vertex = stage == 'vert'
        sym = 'vs' if vertex else 'fs'
        out.append(f'static constexpr char {sym}[]=R"GLSL({shader(False,vertex,fast)})GLSL";')
        source, spv = tmp / ('warp.' + stage), tmp / 'warp.spv'
        source.write_text(shader(True, vertex, fast), encoding='ascii')
        subprocess.run([tools/'glslc', '--target-env=vulkan1.0', '-O', source, '-o', spv], check=True)
        subprocess.run([tools/'spirv-val', '--target-env', 'vulkan1.0', spv], check=True)
        words = [f'0x{w:08x}' for w, in struct.iter_unpack('<I', spv.read_bytes())]
        out.append(f'static constexpr uint32_t {stage}[]={{')
        out.extend(','.join(words[i:i+8])+',' for i in range(0,len(words),8))
        out.append('};')
    out.append('} // namespace optics\n')
    return '\n'.join(out)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('output', type=Path)
    args = p.parse_args()
    option=os.environ.get('PACIFIC_FAST_WARP','0')
    if option not in ('0','1'):
        p.error('PACIFIC_FAST_WARP must be 0 or 1')
    if option=='1':
        validate_fast_mesh(Path(os.environ['PACIFIC_MESH']).read_bytes())
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        code = build(Path(os.environ['SHADER_TOOLS']), Path(tmp), option=='1')
    args.output.write_text(code, encoding='ascii')


if __name__ == '__main__':
    main()
