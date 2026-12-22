#version 450
// SPDX-License-Identifier: Apache-2.0
layout(location=0) flat in vec3 color;
layout(location=0) out vec4 result;
void main() { result = vec4(color,1); }
