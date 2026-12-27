#version 450
// Layout E: one sampled texture in each of three sets.
layout(set=0, binding=0) uniform sampler2D t0;
layout(set=1, binding=0) uniform sampler2D t1;
layout(set=2, binding=0) uniform sampler2D t2;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 o;
void main() {
    o = vec4(texture(t0, vec2(0.5)).r, texture(t1, vec2(0.5)).g, texture(t2, vec2(0.5)).b, 1.0);
}
