#version 450
// Full-screen triangle that reads two uniform buffers in set 1 (layout A).
layout(set=1, binding=0) uniform U0 { vec4 v; } a;
layout(set=1, binding=1) uniform U1 { vec4 v; } b;
layout(location=0) out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0 + a.v.xy + b.v.xy, 0.0, 1.0);
}
