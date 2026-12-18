"""Compile the same GLSL equations for GLES 3.0 and Vulkan 1.1."""
from pathlib import Path
import struct
import subprocess
import sys

tool = Path(sys.argv[1])
out = Path("build")
data = []
for gl in (True, False):
    tag = 'gl' if gl else 'vk'
    for stage in ('scene', 'bounce', 'resolve'):
        multi = stage != 'resolve'
        header = '#version 300 es\n' if gl else '#version 450\n#define PRISM_VK 1\n'
        if multi:
            header += ('#extension GL_OVR_multiview2 : require\n' if gl
                       else '#extension GL_EXT_multiview : require\n')
        if gl:
            header += 'precision highp float;\nprecision highp int;\nprecision highp sampler2DArray;\n'
        vertex = header
        if gl and multi:
            vertex += 'layout(num_views=2) in;\n'
        loc = '' if gl else 'layout(location=0) '
        vertex += loc + 'out vec2 uv;\n'
        frag = header + loc + 'in vec2 uv;\nlayout(location=0) out vec4 color;\n'
        if multi:
            eye = 'int(gl_ViewID_OVR)' if gl else 'int(gl_ViewIndex)'
            vloc = '' if gl else 'layout(location=1) '
            vertex += vloc + 'flat out int viewID;\n'
            frag += vloc + 'flat in int viewID;\n'
        vertex += 'void main(){\nint v=' + ('gl_VertexID' if gl else 'gl_VertexIndex') + ';\n'
        vertex += 'uv=vec2(v==1?2.:0., v==2?2.:0.);\ngl_Position=vec4(uv*2.-1.,0.,1.);\n'
        if multi:
            vertex += 'viewID=' + eye + ';\n'
        vertex += '}\n'
        fields = 'vec4 eye[2], rot[2], tanEye[2], anim, opts;'
        frag += ('uniform ' + fields if gl else 'layout(push_constant) uniform Frame {' + fields + '};') + '\n'
        if stage != 'scene':
            frag += ('' if gl else 'layout(set=0,binding=0) ') + 'uniform sampler2DArray scene;\n'
        frag += Path(stage+'.glsl').read_text()
        uv = 'uv' if gl else 'vec2(uv.x,1.-uv.y)'
        expr = 'shade('+uv+',viewID)' if multi else 'resolve(uv)'
        if stage == 'bounce':
            expr = 'bounceAt(uv,viewID)'
        frag += '\nvoid main(){color=' + expr + ';}\n'
        for suffix, source in [('vert', vertex), ('frag', frag)]:
            name = tag + '_' + stage + '_' + suffix
            path = out / (name + '.' + suffix)
            path.write_text(source)
            if gl:
                data.append(f'constexpr const char {name}[] = R"glsl({source})glsl";')
            else:
                spv = str(path)+'.spv'
                subprocess.run([tool/'glslc', '--target-env=vulkan1.1', '-O', path, '-o', spv], check=True)
                subprocess.run([tool/'spirv-val', '--target-env', 'vulkan1.1', spv], check=True)
                words = (hex(x[0]) for x in struct.iter_unpack('<I', Path(spv).read_bytes()))
                data.append(f'constexpr uint32_t {name}[] = {{'+','.join(words)+'};')
(out/'shaders.h').write_text('\n'.join(data)+'\n')
