#version 450
// Position from the vertex index relative to the first index drawn; the value under test
// comes from the vertex buffer. The flat output is the first vertex's attribute.
layout(push_constant) uniform PC { int base; } pc;
layout(location=0) in uvec4 a;
layout(location=0) flat out uvec4 v;
void main() {
    int i = gl_VertexIndex - pc.base;
    vec2 p = vec2((i << 1) & 2, i & 2);
    v = a;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
