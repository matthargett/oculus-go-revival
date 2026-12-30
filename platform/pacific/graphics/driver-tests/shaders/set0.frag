#version 450
// Colour from the uniform buffer at set 0, binding 0.
layout(set=0, binding=0) uniform U { vec4 color; } u;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 o;
void main() { o = u.color; }
