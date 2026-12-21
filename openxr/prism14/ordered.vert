// SPDX-License-Identifier: GPL-3.0-only
#version 450
layout(push_constant) uniform Layer {
    vec4 rot;
    vec4 offset;
    vec4 shape;
    vec4 crop;
    vec4 tangent;
};
layout(location=0) out vec3 ray;
vec3 rotate(vec3 v) {
    vec3 t=2.0*cross(rot.xyz,v);
    return v+rot.w*t+cross(rot.xyz,t);
}
void main() {
    vec2 uv=vec2(gl_VertexIndex&1,gl_VertexIndex>>1);
    if(shape.z>0.) {
        vec2 xy=uv*2.-1.;
        gl_Position=vec4(xy.x,-xy.y,0.,1.);
        ray=rotate(vec3(xy,-1.));
    } else {
        vec3 p=rotate(vec3((uv-0.5)*shape.xy,0.))+offset.xyz;
        gl_Position=vec4(p.x,-p.y,0.0001,-p.z);
        ray=vec3(uv,0.);
    }
}
