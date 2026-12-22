# SPDX-License-Identifier: GPL-3.0-only
"""Use the already-bound eye uniform in the separate-draw Vulkan client."""
from pathlib import Path


def specialize(source):
    def change(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('unexpected Prism WGSL at ' + old)
        source = source.replace(old, new)

    change(', @location(1) @interpolate(flat,either) eye:u32,', ',')
    change('fn fullscreen(id:u32, eye:u32)', 'fn fullscreen(id:u32)')
    change(',uv,eye);', ',uv);')
    change(',@builtin(instance_index) eye:u32', '')
    change('return fullscreen(id,eye);', 'return fullscreen(id);')
    change('return fullscreen(id,u32(u.opts.w));', 'return fullscreen(id);')
    blocks = source.split('@fragment fn ')
    if len(blocks) != 4 or 'selectedEye' in source:
        raise ValueError('expected three Prism WGSL fragments')
    for n, name in enumerate(('shade', 'bounceAt', 'resolve'), 1):
        block = blocks[n]
        if not block.startswith(name + '('):
            raise ValueError('expected ' + name)
        if 'v.eye' not in block:
            # The detailed floor resolve may already use this uniform.
            if name != 'resolve' or 'let view=u32(u.opts.w);' not in block:
                raise ValueError('unexpected eye source for ' + name)
            continue
        head, sep, body = block.partition('{\n')
        if not sep or not head.startswith(name + '(v:Vertex)'):
            raise ValueError('expected a Vertex input to ' + name)
        blocks[n] = head + sep + '    let selectedEye=u32(u.opts.w);\n' + body.replace('v.eye', 'selectedEye')
    return '@fragment fn '.join(blocks)


if __name__ == '__main__':
    # Keep prism.wgsl intact for the GLES build and source audit.
    shader = Path('shader.h')
    if shader.is_symlink() or shader.resolve().parent.name != 'clients':
        raise SystemExit('expected a scratch Dawn client')
    prefix = 'constexpr const char prismShader[]=R"wgsl('
    suffix = ')wgsl";\n'
    source = Path('prism.wgsl').read_text()
    if shader.read_text() != prefix + source + suffix:
        raise SystemExit('unexpected Dawn shader header')
    shader.write_text(prefix + specialize(source) + suffix)
