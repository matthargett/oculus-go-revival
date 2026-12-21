#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Emit equivalent GLES 3 / Vulkan 1 optics shaders into a C++ header."""

import argparse
import os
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

// Preserve perspective across a triangle by interpolating the rays before
// dividing. Clamp to texel centers even when two eyes share one texture.
vec3 fetchRay(vec3 ray, vec2 extent) {
    vec2 p = ray.xy / max(ray.z, 0.00001);
    vec2 coords = crop.xy + clamp(p*crop.zw, -extent, extent);
    float valid = step(max(abs(ray.x), abs(ray.y)), ray.z);
    return textureLod(src, coords, 0.0).rgb * valid;
}

void main() {
    vec2 extent = max(vec2(0.0), abs(crop.zw) - 0.5/vec2(textureSize(src, 0)));
    color = vec4(fetchRay(r, extent).r, fetchRay(g, extent).g,
                 fetchRay(b, extent).b, 1.0);
    color.rgb *= light;
#ifdef GO_SRGB
    color.rgb = encodeOutput(color.rgb);
#endif
}
"""


def shader(vulkan, vertex):
    code = ['#version 450\n#define GO_VK 1' if vulkan else
            '#version 300 es\nprecision highp float;\nprecision highp int;']
    if not vulkan and not vertex and os.environ.get('PACIFIC_GL_SRGB')=='1':
        code.append('#define GO_SRGB 1')
    for i, name in enumerate(('r', 'g', 'b', 'crop')):
        layout = f'layout(location={i}) ' if vulkan else ''
        flat = 'flat ' if i == 3 else ''
        io = 'out' if vertex else 'in'
        code.append(f'{layout}{flat}{io} vec{4 if i == 3 else 3} {name};')
    layout='layout(location=4) ' if vulkan else ''
    code.append(layout+'flat '+('out' if vertex else 'in')+' float light;')
    code.append(VERT if vertex else FRAG)
    return '\n'.join(code)


def build(tools, tmp):
    out = ['#pragma once', '#include <stdint.h>', 'namespace optics {']
    for stage in ('vert', 'frag'):
        vertex = stage == 'vert'
        sym = 'vs' if vertex else 'fs'
        out.append(f'static constexpr char {sym}[]=R"GLSL({shader(False,vertex)})GLSL";')
        source, spv = tmp / ('warp.' + stage), tmp / 'warp.spv'
        source.write_text(shader(True, vertex), encoding='ascii')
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
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        code = build(Path(os.environ['SHADER_TOOLS']), Path(tmp))
    args.output.write_text(code, encoding='ascii')


if __name__ == '__main__':
    main()
