# SPDX-License-Identifier: GPL-3.0-only
"""Host check of the effect ladder. No headset needed.

  python3 -B test.py SHADER_TOOLS [NODE_MODULES]

SHADER_TOOLS holds glslc and spirv-val. For every rung this compiles the
Vulkan shaders, draws one stereo frame with them on the desktop Vulkan
driver (render.cpp), and checks that rung 5 is byte-identical to the
unedited build. With NODE_MODULES, a directory holding the "webgpu"
package, it also draws the same frame from JavaScript through Dawn
(render.mjs) and requires the two images to agree.
"""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

import ladder

here = Path(__file__).resolve().parent
scene = here.parent
tools = Path(sys.argv[1]).resolve()
modules = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
INNER = '768'


def build(directory, rung):
    (directory / 'build').mkdir(parents=True)
    for name in ('scene.glsl', 'bounce.glsl', 'resolve.glsl'):
        text = (scene / name).read_text()
        if rung is not None and name != 'resolve.glsl':
            text = ladder.specialize(name, text, rung)
        (directory / name).write_text(text)
    shutil.copy(scene / 'shaders.py', directory)
    subprocess.run([sys.executable, '-B', 'shaders.py', tools], cwd=directory, check=True)
    return (directory / 'build' / 'shaders.h').read_bytes()


def difference(a, b):
    """Largest and mean absolute difference over the colour bytes of two RGBA dumps."""
    assert len(a) == len(b) == 1280 * 1440 * 8
    worst = total = 0
    for i in range(0, len(a), 4):
        for k in range(3):
            d = abs(a[i + k] - b[i + k])
            total += d
            worst = max(worst, d)
    return worst, total / (len(a) * .75)


with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-Wall', '-Wextra',
                    '-Wno-missing-field-initializers', here / 'render.cpp', '-lvulkan', '-o', tmp / 'render'], check=True)
    original = build(tmp / 'original', None)
    last = None
    for rung in range(ladder.FULL + 1):
        d = tmp / f'r{rung}'
        header = build(d, rung)
        assert (header == original) == (rung == ladder.FULL), 'only the top rung may equal the unedited build'
        subprocess.run([tmp / 'render', d / 'build', INNER, d / 'glsl.rgba'], check=True)
        glsl = (d / 'glsl.rgba').read_bytes()
        assert glsl != last, f'rung {rung} draws the same picture as rung {rung - 1}'
        last = glsl
        line = f'rung {rung} {ladder.RUNGS[rung]:8} vulkan ok'
        wgsl = ladder.specialize('prism.wgsl', (scene / 'dawn' / 'prism.wgsl').read_text(), rung)
        assert (wgsl == (scene / 'dawn' / 'prism.wgsl').read_text()) == (rung == ladder.FULL)
        if modules:
            (d / 'prism.wgsl').write_text(wgsl)
            subprocess.run(['node', here / 'render.mjs', d / 'prism.wgsl', INNER, d / 'wgsl.rgba'], check=True,
                           env={**os.environ, 'NODE_PATH': str(modules)}, stdout=subprocess.DEVNULL)
            worst, mean = difference(glsl, (d / 'wgsl.rgba').read_bytes())
            # Two compilers and one rasterizer: allow rounding, not a different picture.
            assert worst <= 6 and mean < .05, f'rung {rung}: WGSL differs from GLSL, max {worst} mean {mean:.3f}'
            line += f', dawn matches (max {worst}/255, mean {mean:.4f})'
        print(line)
    patched = ladder.specialize('prism.cpp', '        LOG("PrismConfig inner=%d center=%.3f linear=%d check=%d",'
                                'inner,center,scaled,inspectEyes);\n', 2)
    assert 'PrismRung rung=2 effects=shadows' in patched
    for bad in (-1, 6):
        try:
            ladder.specialize('scene.glsl', (scene / 'scene.glsl').read_text(), bad)
        except ValueError:
            continue
        raise AssertionError('accepted rung %d' % bad)
print('ladder ok')
