#version 450
layout(location=0) out vec2 uv;
layout(location=1) flat out int view;
void main() {
    uv=vec2(gl_VertexIndex==1?2.:0., gl_VertexIndex==2?2.:0.);
    gl_Position=vec4(uv*2.-1.,0.,1.);
    view=0;
}
