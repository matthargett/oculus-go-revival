// SPDX-License-Identifier: GPL-3.0-only
// Ray and eye origin in layer coordinates. For an inner surface take
// the farther crossing of the cylinder or sphere.
vec2 curvedUV(bool cylinder, vec3 origin, vec3 ray, vec4 params) {
    float radius=params.x;
    vec3 p=ray;
    if(radius>0.) {
        vec3 d=cylinder?vec3(ray.x,0.,ray.z):ray;
        vec3 o=cylinder?vec3(origin.x,0.,origin.z):origin;
        float a=dot(d,d),b=dot(o,d),c=dot(o,o)-radius*radius;
        float disc=b*b-a*c;
        if(disc<0. || a<1e-8)discard;
        float t=(sqrt(disc)-b)/a;
        if(t<=0.)discard;
        p=origin+t*ray;
    }
    float angle=atan(p.x,-p.z);
    float v=cylinder?0.5+p.y*params.z/(radius*params.y):
        (atan(p.y,length(p.xz))-params.w)/(params.z-params.w);
    return vec2(0.5+angle/params.y,v);
}
