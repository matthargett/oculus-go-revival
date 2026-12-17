"""Offline checks of the generated shaders, stereo warp and packaged libraries."""
import math
from pathlib import Path
import struct
import zipfile

root = Path(__file__).resolve().parent / 'build'


def instructions(module):
    data = (root / module).read_bytes()
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    assert words[0] == 0x07230203
    i = 5
    while i < len(words):
        n = words[i] >> 16
        assert n > 0 and i + n <= len(words)
        yield words[i] & 65535, words[i + 1:i + n]
        i += n


def shaders():
    vertex = list(instructions("vk_scene_vert.vert.spv"))
    # SPIR-V OpCapability MultiView and OpDecorate BuiltIn ViewIndex.
    assert (17, (4439,)) in vertex
    assert any(op == 71 and w[1:] == (11, 4440) for op, w in vertex)
    for stage in ("scene", "resolve"):
        frag = instructions("vk_" + stage + "_frag.frag.spv")
        # OpMemberDecorate Offset must agree with the 128-byte C++ Frame.
        offsets = {w[1]: w[3] for op, w in frag if op == 72 and w[2] == 35}
        assert offsets == {0: 0, 1: 32, 2: 64, 3: 96, 4: 112}
    assert "gl_ViewID_OVR" in (root / "gl_scene_vert.vert").read_text()


def warp():
    for side in (320, 352, 384, 416, 448, 512, 640, 768, 1024):
        a = side / 1024

        def encode(x):
            return x * (a + (1 - a) * abs(x))

        def decode(x):
            return 2 * x / (a + math.sqrt(a*a + 4*(1-a)*abs(x)))

        # One source texel corresponds to one output pixel at the center.
        assert abs(encode(1e-7)*1024 / 1e-7 - side) < 1e-4
        last = -2
        for i in range(1025):
            x = 2*i/1024 - 1
            d = decode(x)
            assert -1 <= d <= 1 and d > last
            assert abs(encode(d) - x) < 1e-12
            assert abs(d + decode(-x)) < 1e-12
            last = d


def lighting():
    # Verify our finite-cylinder integral against ray marching the same
    # occlusion volume, including the shadow's cap and the near-parallel case.
    def dot(a, b):
        return sum(x*y for x, y in zip(a, b))

    def sub(a, b, t):
        return [x - t*y for x, y in zip(a, b)]

    def unit(d):
        n = math.sqrt(dot(d, d))
        return [v/n for v in d]

    def chord(v, ray, light, end, radius):
        k, z = dot(ray, light), dot(v, light)
        d = sub(ray, light, k)
        a = max(.0001, 1 - k*k)
        mid = dot(v, d)/a
        closest = sub(sub(v, light, z), d, mid)
        half = math.sqrt(max(0, (radius**2 - dot(closest, closest))/a))
        cap = z / (min(-.0001, k) if k < 0 else max(.0001, k))
        lo, hi = max(0, mid-half), min(end, mid+half)
        return max(0, hi - max(lo, cap) if k < 0 else min(hi, cap) - lo)

    for light in (unit((-.49, .837, .241)), unit((.6772, .6791, -.2831))):
        for v in ((-.64, -.43, -2.55), (.64, -.64, -2.15)):
            for ray in (unit(v), unit(sub(v, light, .8)), unit((1, 0, 0)), light):
                for end in (2.2, 5.5):
                    n, samples, r = 0, 2048, .49
                    for j in range(samples):
                        d = sub(v, ray, end*(j+.5)/samples)
                        z = dot(d, light)
                        n += z > 0 and dot(d, d)-z*z < r*r
                    assert abs(chord(v, ray, light, end, r) - n*end/samples) <= end/samples

    # Opposed horizon samples cancel planar depth slopes. A close red
    # emitter contributes red light. Far geometry contributes nothing.
    def horizon(h, radius=.018):
        def visibility(v):
            x = min(1., max(0., (abs(v)-.035)/.12))
            return 1-x*x*(3-2*x)
        slopes = [v/math.hypot(v, radius) * visibility(v) for v in h]
        weight = .5*max(0, sum(slopes)-.08)
        return [max(0, s)*weight for s in slopes]

    for delta in (0, .01, .05, .17):
        assert horizon([delta, -delta]) == [0, 0]
    assert horizon([.2, .2]) == [0, 0]
    red, blue = horizon([.031, 0])
    assert 0 < red <= 1 and blue == 0
    assert horizon([0, .031]) == [blue, red]

    # Each path must light the reflected receiver and the primary,
    # integrating the same number of per-eye horizon samples.
    for path in ('scene.glsl', 'dawn/prism.wgsl'):
        text = (root.parent / path).read_text()
        assert all(text.count(t) == 1 for t in ('beam(blue,', 'beam(sun,', 'tile(surface,1.)*radiance'))
        assert text.count('chord(') == 5
    for path in ('resolve.glsl', 'dawn/prism.wgsl'):
        assert (root.parent / path).read_text().count('horizon(at,') == 3


def packages():
    for variant in ("gles", "pixel"):
        with zipfile.ZipFile(root / ("prism-" + variant + ".apk")) as apk:
            native = {n for n in apk.namelist() if n.endswith(".so")}
            assert all(n.startswith("lib/arm64-v8a/") for n in native)
            libs = {Path(n).name for n in native}
            assert {"libopenxr_loader.so", "libprism.so"} <= libs
            assert ("libgo_vk.so" in libs) == (variant == "pixel")
            assert "libvulkan.so" not in libs and "libvrapi.so" not in libs


if __name__ == "__main__":
    shaders()
    warp()
    lighting()
    packages()
    print("Prism lighting, shader, warp and ARM64 package checks passed.")
