#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Positive control for shader private access in a disposable Prism client.

Run only on a prepared scratch copy of scene/shaders.py before compilation.
Modifies Vulkan vertex depth inside the valid clip range. No side effects on
the fragment shader, view index, XY position, UV coordinates or coverage.
"""
from pathlib import Path


def controls():
    # First test indexing private storage. This can require private memory
    # even in the absence of high register pressure.
    table = """
    float scratch[128];
    float x = float(v) * 0.219;
    for (int i = 0; i < 128; ++i) {
        x = fract(x * 1.9187 + 0.1234);
        scratch[i] = x;
    }
    int k = (v * 53 + int(x * 128.0)) & 127;
    gl_Position.z = 0.25 + 0.01 * scratch[k];
"""
    # Second test register pressure with no indexed storage. Produce more
    # scalar values than available scalar registers and consume in reverse.
    # A compiler may rematerialize computations instead of spilling.
    out = ['precise float a0 = fract(float(v) * 0.245 + 0.135);']
    for i in range(1, 281):
        out.append(f'precise float a{i} = fract(a{i-1} * 1.917 + 0.276);')
    out.append('precise float y = a280;')
    for i in reversed(range(280)):
        out.append(f'y = fract(y * 1.062 + a{i});')
    out.append('gl_Position.z = 0.25 + 0.01 * y;')
    return table, '\n'.join(out) + '\n'


def configure(source):
    needle = "        vertex += '}\\n'"
    if source.count(needle) != 1:
        raise ValueError('unexpected Prism generator')
    table, pressure = controls()
    code = (f'        if not gl:\n'
            f'            vertex += {table!r} if multi else {pressure!r}\n')
    return source.replace(needle, code + needle)


if __name__ == '__main__':
    path = Path('shaders.py')
    path.write_text(configure(path.read_text()))
