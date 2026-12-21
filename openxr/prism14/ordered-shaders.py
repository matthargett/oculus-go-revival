# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import os
import struct
import subprocess


def build():
    tools = Path(os.environ['SHADER_TOOLS'])
    with Path('build/ordered-shaders.h').open('w') as out:
        out.write('constexpr char curved_glsl[]=R"glsl(' + Path('curved.glsl').read_text() + ')glsl";\n')
        for name in ['vert', 'frag', 'cube']:
            stage = 'frag' if name == 'cube' else name
            flags = ['-DCUBE'] if name == 'cube' else []
            src = Path('ordered.'+stage)
            spv = Path('build/ordered.'+name+'.spv')
            subprocess.run([tools/'glslc', *flags, '--target-env=vulkan1.0', '-O', src, '-o', spv], check=True)
            subprocess.run([tools/'spirv-val', '--target-env', 'vulkan1.0', spv], check=True)
            words = [hex(word) for (word,) in struct.iter_unpack('<I', spv.read_bytes())]
            out.write('constexpr uint32_t ordered_'+name+'[]={'+','.join(words)+'};\n')


if __name__ == '__main__':
    build()
