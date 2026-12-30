# SPDX-License-Identifier: GPL-3.0-only
"""Build Prism with a chosen number of its effects, to price each one.

Each rung adds one effect to the rung below. The pass count, the targets
and the draw calls are the same on every rung; only fragment shader work
changes, so the difference between two rungs is the cost of that effect.

  0  passes     every pass runs, but the scene pass writes a gradient
  1  primary    primary rays, two unshadowed lights, sky and floor
  2  shadows    + analytic soft shadows from both lights
  3  mirror     + the second ray traced from the two mirrored cubes
  4  fog        + shadow volumes, in-scattering and extinction
  5  bounce     + the screen-space bounce: the complete, unedited scene

The pinned GLSL and WGSL stay untouched. A build script copies them to a
scratch directory and calls this file on the copies. Every edit must
match the source exactly once, so a changed shader stops the build.

  python3 ladder.py RUNG FILE...        rewrite scratch copies in place
  python3 ladder.py --stdout RUNG NAME  read that file's text on stdin, print the rung
"""
from pathlib import Path
import sys

RUNGS = ('passes', 'primary', 'shadows', 'mirror', 'fog', 'bounce')
FULL = len(RUNGS) - 1


def specialize(name, text, rung):
    """Return the source of file `name` for this rung. Rung 5 returns shaders unchanged."""
    if not 0 <= rung <= FULL:
        raise ValueError(f'rung must be 0..{FULL}')
    wg = name == 'prism.wgsl'

    def find(marker):
        if text.count(marker) != 1:
            raise ValueError(f'unexpected Prism source at {marker!r}')
        return text.index(marker)

    def edit(old, new):
        nonlocal text
        find(old)
        text = text.replace(old, new)

    def cut(first, until, new=''):
        """Replace everything from `first` up to, not including, `until`. None means end of file."""
        nonlocal text
        a = find(first)
        b = len(text) if until is None else find(until)
        if b <= a:
            raise ValueError(f'Prism source out of order at {first!r}')
        text = text[:a] + new + text[b:]

    if name == 'prism.cpp':
        # Present only in the Android 14 clients, after their own patch.
        line = '        LOG("PrismConfig inner=%d center=%.3f linear=%d check=%d",inner,center,scaled,inspectEyes);'
        edit(line, line + f'\n        LOG("PrismRung rung={rung} effects={RUNGS[rung]}");')
        return text
    if name not in ('scene.glsl', 'bounce.glsl', 'prism.wgsl'):
        raise ValueError('unknown Prism file ' + name)

    if rung < 5 and name != 'scene.glsl':
        # The bounce pass still runs and still samples the scene once.
        if wg:
            # Dawn derives the bind group from what the shader names, so keep the uniform.
            cut('    if (p.a>=.68) { return vec4f(p.rgb,1.); }', '@fragment fn resolve(',
                '    _ = u.opts.x;\n    return vec4f(p.rgb,1.);\n}\n\n')
        else:
            cut('    if (p.a>=.68) return vec4(p.rgb,1.);', None, '    return vec4(p.rgb,1.);\n}\n')
    if name == 'bounce.glsl':
        return text

    if rung < 1:
        if wg:
            cut('    var q=2.*v.uv-1.;', '// Opposite horizon samples approximate',
                '    _ = u.opts.x;\n    return vec4f(v.uv.x,1.-v.uv.y,f32(v.eye),1.);\n}\n\n')
        else:
            cut('    vec2 q = 2.0*uv-1.0;', None, '    return vec4(uv,float(view),1.);\n}\n')
        return text
    if rung < 4:
        cut('    let lost:f32=chord(' if wg else '    float lost=chord(',
            '    return vec3f(max(0.,dot(normal,l))*(1.-occ)' if wg else
            '    return vec3(max(0.,dot(normal,l))*(1.-occ)')
        edit('                phase*max(0.,endT-1.7*lost));', '                0.);')
        edit('    col=(col+specular)*exp(-.038*endT)+.020*scatter;', '    col=col+specular;')
    if rung < 3:
        # The cubes then mirror the pavilion only.
        cut('    if (id==1.) {\n        ' + ('let floorT' if wg else 'float floorT'),
            '    let span=max(vec2f(.0001)' if wg else '    // Evaluate derivatives after ray paths reconverge')
        cut('        if (r.y < -.01) { refl=mix(env,tile(surface' if wg else
            '        if (r.y<-.01) refl=mix(env,tile(surface',
            '        let bevel:f32=' if wg else '        float bevel=')
    if rung < 2:
        cut('    if (surface.z > -7. && surface.z < 1. && abs(surface.x)<5.) {',
            '    let spec:f32=max(0.,dot(r,l));' if wg else '    float spec = max(0.,dot(r,l));')
    return text


if __name__ == '__main__':
    if len(sys.argv) == 4 and sys.argv[1] == '--stdout' and sys.argv[2].isdigit():
        sys.stdout.write(specialize(sys.argv[3], sys.stdin.read(), int(sys.argv[2])))
        sys.exit(0)
    if len(sys.argv) < 3 or not sys.argv[1].isdigit():
        sys.exit(__doc__)
    for arg in sys.argv[2:]:
        path = Path(arg)
        path.write_text(specialize(path.name, path.read_text(), int(sys.argv[1])))
    print(f'Prism rung {sys.argv[1]} ({RUNGS[int(sys.argv[1])]}):', *sys.argv[2:])
