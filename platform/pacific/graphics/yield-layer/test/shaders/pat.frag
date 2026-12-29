#version 450
// A pattern that differs at every pixel and uses screen-space derivatives, with a loop for cost.
// tint makes two draws of the same pixel tell apart. No textures, no descriptors.
layout(push_constant) uniform P { int iters; float tint; } p;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 o;
void main() {
    vec2 z = uv;
    float a = 0.0;
    for (int i = 0; i < p.iters; ++i) {
        z = fract(z * 1.7 + vec2(0.13, 0.71) + a);
        a += sin(z.x * 6.2831853) * 0.001;
    }
    float d = fwidth(sin(gl_FragCoord.x * 0.37) * cos(gl_FragCoord.y * 0.23));
    o = vec4(fract(z.x + p.tint), fract(gl_FragCoord.y / 256.0 + p.tint), d * 2.0, 0.25 + p.tint);
}
