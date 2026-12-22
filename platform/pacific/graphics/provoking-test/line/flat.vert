#version 450
// SPDX-License-Identifier: Apache-2.0
layout(location=0) flat out vec3 color;
void main() {
    const vec2 vertices[2] = vec2[](vec2(-.75,-.6875), vec2(.75,.1875));
    gl_Position = vec4(vertices[gl_VertexIndex],0,1);
    color = mat3(1.0)[gl_VertexIndex];
}
