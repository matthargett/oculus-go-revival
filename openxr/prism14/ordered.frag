// SPDX-License-Identifier: GPL-3.0-only
#version 450
layout(push_constant) uniform Layer {
    vec4 rot;
    vec4 offset;
    vec4 shape;
    vec4 crop;
    vec4 tangent;
};
layout(set=0,binding=0) uniform sampler2D src;
layout(location=0) in vec3 ray;
layout(location=0) out vec4 color;
void main() {
    vec2 uv=ray.xy;
    if(shape.z>0.) {
        if(ray.z>=-1e-6)discard;
        uv=(uv/-ray.z-tangent.xy)*tangent.zw;
        if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))discard;
    }
    uv.y=1.-uv.y;
    vec2 halfTexel=0.5/vec2(textureSize(src,0));
    vec2 xy=crop.xy+clamp(uv*crop.zw,halfTexel,max(halfTexel,crop.zw-halfTexel));
    color=textureLod(src,xy,0.);
    if(shape.w==0.)color.a=1.;
    else if(shape.w==2.)color.rgb*=color.a;
}
