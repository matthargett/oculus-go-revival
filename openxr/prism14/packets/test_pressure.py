# SPDX-License-Identifier: GPL-3.0-only
"""Check the two diagnostic vertex shaders after optimized SPIR-V compilation."""
import math
from os import environ
from pathlib import Path
from struct import pack, unpack, unpack_from
import subprocess
from tempfile import TemporaryDirectory
from unittest import TestCase, main

from pressure import controls


def f32(x):
    return unpack('<f', pack('<f', x))[0]


def check(data, vertex):
    """Evaluate only the precise FP32 recurrence and its index dependency."""
    input_id = float_id = depth = None
    values = {}
    precise = set()
    produced = {}
    used = {}
    results = []
    arithmetic = 0
    offset = 20
    while offset < len(data):
        op, n = unpack_from('<HH', data, offset)
        if not n:
            raise ValueError('bad instruction size')
        p = unpack_from(f'<{n-1}I', data, offset + 4)
        offset += n * 4
        if op == 71 and p[1:] == (11, 42):  # BuiltIn VertexIndex
            input_id = p[0]
        elif op == 71 and p[1:] == (42,):   # NoContraction
            precise.add(p[0])
        elif op == 22 and p[1] == 32:
            float_id = p[0]
        elif op == 43 and p[0] == float_id:
            values[p[1]] = unpack('<f', pack('<I', p[2]))[0]
        elif op == 61 and p[2] == input_id:
            values[p[1]] = vertex
        elif op == 111:  # ConvertSToF
            values[p[1]] = f32(values[p[2]])
        elif op == 110:  # ConvertFToS
            values[p[1]] = int(values[p[2]])
            if values[p[1]] != 0:
                raise ValueError('replay changed vertex index')
        elif op == 128:  # IAdd
            values[p[1]] = values[p[2]] + values[p[3]]
        elif op in (129, 133):  # FAdd, FMul
            if p[1] not in precise:
                raise ValueError('missing NoContraction')
            a, b = (values[k] for k in p[2:])
            values[p[1]] = f32(a + b if op == 129 else a * b)
            arithmetic += 1
            for src in p[2:]:
                if src in produced:
                    used[src] = offset
        elif op == 12 and p[3] == 10:  # GLSL.std.450 Fract
            x = values[p[4]]
            values[p[1]] = f32(x - math.floor(x))
            results.append(values[p[1]])
            produced[p[1]] = offset
        elif op == 12 and p[3] == 50:  # final position.z Fma
            a, b, c = (values[k] for k in p[4:])
            depth = f32(a * b + c)
            used[p[5]] = offset
    if depth is None or len(used) != len(produced) or arithmetic != 2 * len(results):
        raise ValueError('unexpected data flow')
    peak = max(sum(produced[r] <= k < used[r] for r in used) for k in produced.values())
    return results, depth, peak


def build(path, body):
    tool = Path(environ['SHADER_TOOLS'])
    source = '#version 450\nvoid main(){int v=gl_VertexIndex;gl_Position=vec4(0,0,0,1);\n'
    shader = path / 'resolve.vert'
    shader.write_text(source + body + '}\n')
    out = path / 'resolve.spv'
    subprocess.run([tool/'glslc', '--target-env=vulkan1.1', '-O', shader, '-o', out], check=True)
    subprocess.run([tool/'spirv-val', '--target-env', 'vulkan1.1', out], check=True)
    return out.read_bytes()


class Pressure(TestCase):
    def test_checkpoint(self):
        a, pressure = controls(False)
        b, relief = controls(True)
        self.assertEqual(a, b)
        with TemporaryDirectory() as directory:
            normal, replay = (build(Path(directory), body) for body in (pressure, relief))
        for vertex in range(3):
            x, z, peak = check(normal, vertex)
            y, z2, peak2 = check(replay, vertex)
            self.assertEqual(len(x), 561)
            self.assertEqual(y, x[:441] + x[:120] + x[441:])
            self.assertEqual(pack('<f', z), pack('<f', z2))
            self.assertEqual((peak, peak2), (281, 161))


if __name__ == '__main__':
    main()
