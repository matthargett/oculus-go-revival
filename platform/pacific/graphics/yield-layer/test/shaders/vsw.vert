#version 450
// A vertex shader that writes memory. Only its SPIR-V is used, by the logic test: a draw with
// such a shader must not be re-issued in strips, because each strip would repeat the write.
layout(set=0,binding=0) buffer B { uint count; } b;
void main() {
    b.count += 1u;
    gl_Position = vec4(0.0);
}
