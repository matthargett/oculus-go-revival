#version 450
// Layout D: sets 0 and 2 used, set 1 has no bindings.
layout(set=0, binding=0) uniform U0 { vec4 color; } u0;
layout(set=0, binding=1) uniform sampler2D t0;
layout(set=2, binding=0) uniform U2 { vec4 color; } u2;
layout(set=2, binding=1) readonly buffer S2 { vec4 color; } s2;
layout(set=2, binding=2) uniform sampler2D t2;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 o;
void main() {
    o = vec4(u0.color.r * texture(t0, vec2(0.5)).r,
             u2.color.g * texture(t2, vec2(0.5)).g,
             s2.color.b, 1.0);
}
