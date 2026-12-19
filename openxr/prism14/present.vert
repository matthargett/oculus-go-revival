#version 450
layout(location=0) out vec2 v;
void main() {
    v=vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2);
    gl_Position=vec4(2.*v-1.,0.,1.);
}
