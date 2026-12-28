#version 450
// Fixed arithmetic work per pixel; the loop count sets the cost. No textures, no descriptors.
layout(push_constant) uniform P { int iters; } p;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 o;
void main() {
    vec2 z = uv;
    float a = 0.0;
    for (int i = 0; i < p.iters; ++i) {
        z = fract(z * 1.7 + vec2(0.13, 0.71) + a);
        a += sin(z.x * 6.2831853) * 0.001;
    }
    o = vec4(z, fract(a), 1.0);
}
