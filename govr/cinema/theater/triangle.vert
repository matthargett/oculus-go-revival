#version 450
#ifdef STEREO
#extension GL_EXT_multiview : require
layout(location=1) flat out int eye;
#endif
layout(location=0) out vec2 uv;
void main() {
    uv=vec2(gl_VertexIndex==1 ? 2. : 0.,gl_VertexIndex==2 ? 2. : 0.);
    gl_Position=vec4(uv*2.-1.,0.,1.);
#ifdef STEREO
    eye=int(gl_ViewIndex);
#endif
}
