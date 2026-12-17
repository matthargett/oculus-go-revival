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
    for side in (448, 512, 640, 768, 1024):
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
    packages()
    print("Prism shader, warp and ARM64 package checks passed.")
