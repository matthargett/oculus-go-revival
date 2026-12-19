#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform sampler2DArray scene;
layout(push_constant) uniform Selection { int eye; };

void main() {
    // Exact inverse density mapping. Restore a rectilinear projection for VrApi.
    vec2 d = 2.*uv - 1.;
    vec2 src = .5 + d/(.375 + sqrt(.375*.375 + 2.5*abs(d)));
    color = texture(scene, vec3(src,float(eye)));
}
