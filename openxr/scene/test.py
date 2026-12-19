"""Offline checks of the generated shaders, stereo warp and packaged libraries."""
import math
from pathlib import Path
import struct
import os
import subprocess
import tempfile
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
    for stage in ("scene", "bounce", "resolve"):
        frag = instructions("vk_" + stage + "_frag.frag.spv")
        # OpMemberDecorate Offset must agree with the 128-byte C++ Frame.
        offsets = {w[1]: w[3] for op, w in frag if op == 72 and w[2] == 35}
        assert offsets == {0: 0, 1: 32, 2: 64, 3: 96, 4: 112}
    for api, suffix in (("gl",".vert"), ("vk",".vert.spv")):
        # Both passes use the same multiview vertex program.
        assert (root/(api+"_scene_vert"+suffix)).read_bytes()==(root/(api+"_bounce_vert"+suffix)).read_bytes()
    assert "gl_ViewID_OVR" in (root / "gl_scene_vert.vert").read_text()


def quality():
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "quality"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra",
                        "-Werror", root.parent / "test_quality.cpp", "-o", exe], check=True)
        subprocess.run([exe], check=True)


def warp():
    # Test both eyes, asymmetric frusta and the inverted Vulkan y axis.
    for side, output in ((320,1024), (384,1024), (320,1280), (360,1440),
                         (512,1024), (768,1024), (1536,1536), (320,2560)):
        a = side/output
        for center in (-.094, 0., .107):
            for radius in (0., min(.10/a, .5), .5):
                def encode(x, c=center):
                    d = x-c
                    s = math.copysign(1., d)
                    edge = 1-s*c
                    z = max(abs(d)-radius*edge, 0)/(1-radius)
                    return c+a*d+s*(1-a)*z*z/edge

                def decode(x):
                    d = x-center
                    s = math.copysign(1., d)
                    edge = 1-s*center
                    extra = max(abs(d)-a*radius*edge, 0)
                    b = (1-a)/(edge*(1-radius)**2)
                    deriv = math.sqrt(a*a+4*b*extra)
                    return center+s*((abs(d)-extra)/a+2*extra/(a+deriv)), deriv

                expected = output if a==1 else side*radius
                lo, hi = [encode(center+sign*(1-sign*center)*radius) for sign in (-1,1)]
                if a!=1:
                    assert math.isclose((hi-lo)*output/2, expected, abs_tol=1e-9)
                last = -2
                for i in range(output+1):
                    x = 2*i/output-1
                    d, deriv = decode(x)
                    assert abs(d)<=1+1e-12 and d>last
                    assert abs(encode(d)-x)<1e-12
                    # Bounce offsets use the forward slope at the source.
                    delta=d-center
                    distance=abs(delta)/(1-math.copysign(1.,delta)*center)
                    slope=a+2*(1-a)*max(distance-radius,0)/(1-radius)**2
                    assert math.isclose(slope,deriv,abs_tol=1e-12)
                    assert abs(encode(-d, -center)+x)<1e-12
                    assert abs((encode(d+1e-6)-encode(d-1e-6))/2e-6-deriv)<1e-5
                    if lo<x<hi or a==1:
                        assert math.isclose(deriv, a, abs_tol=1e-12)
                    last=d


def checker():
    # Numerical integration across tile boundaries and the horizon.
    def triangle(x):
        return 1-abs(x%2-1)

    def average(x,w):
        return (triangle(x+.5*w)-triangle(x-.5*w))/w

    for x in (-17.3, -1., -.25, -.001, 0., .47, 1., 1.01, 1.5):
        for w in (.0001,.01,.15,.78,1.,2.,5.1):
            n = 2048
            approx = sum((-1)**int(math.floor(x+w*((i+.5)/n-.5))) for i in range(n))/n
            assert abs(average(x,w)-approx)<.004
            assert abs(average(x,w)+average(x+1,w))<1.e-9
    for path in ("scene.glsl","dawn/prism.wgsl"):
        text=(root.parent/path).read_text()
        assert text.count("fwidth(surface.xz)")==1
        assert "tileIntegral(s+radius)-tileIntegral(s-radius)" in text
    # A subpixel camera shift around a checker edge should transition
    # gradually instead of flipping the entire source pixel.
    sweep=[average(i*.001,.04) for i in range(-40,41)]
    assert max(abs(a-b) for a,b in zip(sweep,sweep[1:]))<.051

    # Reproduce the reported center-of-lens pitch artifact. Sweep across
    # the twelfth tile boundary at a 90-degree FoV inside the 1:1 plateau.
    # This is an idealized coverage calculation, before shading and optics.
    pitch = math.atan(1.32*1.45/12)
    for side in (1024, 1440):
        point, filtered = [], []
        for i in range(-20,21):
            tilt = pitch+math.radians(i*.005)
            def floor_z(v):
                c, s = math.cos(tilt), math.sin(tilt)
                return -1.32*1.45*(c+v*s)/(s-v*c)
            z = floor_z(0.)
            span = abs(floor_z(1./side)-floor_z(-1./side))
            point.append(math.floor(z)%2)
            filtered.append(.5-.5*average(z,span))
        assert max(abs(a-b) for a,b in zip(point,point[1:]))==1
        assert max(abs(a-b) for a,b in zip(filtered,filtered[1:]))<.07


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
        assert all(text.count(t) == 1 for t in ('beam(blue,', 'beam(sun,', 'tile(surface,1.,span)*radiance'))
        assert text.count('chord(') == 5
    for path in ('bounce.glsl', 'dawn/prism.wgsl'):
        text=(root.parent/path).read_text()
        assert text.count('horizon(')==4
        assert 'bounceAt(' in text
    resolve=(root.parent/'resolve.glsl').read_text()
    assert 'horizon(' not in resolve and resolve.count('texture(')==1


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
    quality()
    warp()
    checker()
    lighting()
    packages()
    print("Prism lighting, shader, extents, stereo warp, checker filter and ARM64 package checks passed.")
