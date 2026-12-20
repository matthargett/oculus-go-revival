# SPDX-License-Identifier: GPL-3.0-only
"""Host checks for the mixed-rate near floor, with the pinned Prism inputs."""
from math import cos, sin, sqrt
from pathlib import Path
from os import environ
from detail import apply, gl_tile
from shadow import specialize

scene = Path(environ['REPO'])/'openxr/scene'
tile = gl_tile((scene/'scene.glsl').read_text())
for file in ['scene.glsl','bounce.glsl','resolve.glsl','dawn/prism.wgsl']:
    name = Path(file).name
    old = specialize(name, (scene/file).read_text())
    new = apply(name, old, tile)
    if name in ('scene.glsl','prism.wgsl'):
        assert new.count('tile(surface,1.,span)') == 1
        assert 'tile(p,fade*smoothstep(5.1,6.7,' in new
    if name in ('bounce.glsl','prism.wgsl'):
        assert new.count('horizon(') == 4
        assert 'onPlane*(1.-smoothstep(.51,.67,p.a))' in new
    if name == 'prism.wgsl':
        multi, resolve = new.split('@fragment fn resolve(')
        assert 'v.eye' in multi and 'v.eye' not in resolve
        assert 'let view=u32(u.opts.w);' in resolve
        assert 'textureSample(scene,linearFilter,uv,i32(view))' in resolve
        for field in ('eye', 'rot', 'tanEye'):
            assert f'u.{field}[view]' in resolve
    if name in ('resolve.glsl','prism.wgsl'):
        assert 'tile(point,1.,span)' in new
        assert new.index('fwidth(point.xz)') < new.index('if (p.a<.002)')
        assert '.20316,.25688,.30336' in new
        assert '.020412,.013392,.021762' in new
    if name in ('bounce.glsl','resolve.glsl'):
        assert '#ifdef PRISM_VK\n    at.y=1.-at.y;' in new
gl = apply('gles.cpp', (scene/'gles.cpp').read_text())
for prog in ('bounce','resolve'):
    for field in ('eye','rot'):
        assert gl.count(f'glGetUniformLocation(gl.{prog},"{field}")') == 1

# The 10 m range has quantization error <= 10/(2*255) m along a ray.
# Tilt and roll vary the dot product with the ground normal. Check the tag
# at RGBA8 precision, then reject a nearer surface 5 cm above the plane.
def tagged(slope, height, ray_distance):
    quantized = round(ray_distance * 25.5) / 25.5
    return abs(quantized*slope+height) < .0201*abs(slope)+.0002


count = 0
for pitch in (-1.4,-.95,-.35,0.,.45):
    for roll in (-.6,0.,.6):
        for height in (1.28,1.32,1.36):
            for x in range(-40,41):
                for y in range(-42,43):
                    u, v = x / 40., y / 38.
                    vertical = ((u*sin(roll)+v*cos(roll))*cos(pitch)+sin(pitch))
                    slope = vertical/sqrt(1.+u*u+v*v)
                    if slope >= -height/6.7:
                        continue
                    assert tagged(slope,height,-height/slope)
                    assert not tagged(slope,height,-(height-.05)/slope)
                    count += 1

# In the ideal model, tone mapping the original illumination should match
# reapplying its checker albedo to a neutral tile. Also bound the result
# after RGB quantization and when the fog estimate exceeds input intensity.
for dim,bright,mean,fog_slope in zip((.003,.014,.048),(.42,.52,.58),
                                    (.20316,.25688,.30336),(.020412,.013392,.021762)):
    assert abs(mean-(dim+(bright-dim)*.48)) < 1e-6
    for z in (1.32,3.,5.,5.5):
        fog = z*fog_slope
        for d in (0.,.02,.5,1.,2.,8.):
            c = (mean*d+fog)/(1.+mean*d+fog)
            for step in range(101):
                a = dim+(bright-dim)*step/100.
                light = d*a+fog
                e = c+(a/mean-1.)*max(0.,c-fog*(1.-c))
                assert abs(e/(1.-c+e)-light/(1.+light)) < 1e-6
                for sample in (0.,1.,round(sqrt(c)*255.)**2/255.**2):
                    e = sample+(a/mean-1.)*max(0.,sample-fog*(1.-sample))
                    assert 0. <= e/(1.-sample+e) <= 1.
print(f'PASS {count} tilted floor rays and occluders, tone mapping, shader wiring')
