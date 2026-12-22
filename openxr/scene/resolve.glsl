vec4 resolve(vec2 uv) {
    vec2 at=uv, deriv=vec2(1.);
    if (opts.x<1.) {
        vec4 t=tanEye[int(opts.w)];
        vec2 c= -(t.xz+t.yw)/(t.yw-t.xz);
#ifdef PRISM_VK
        // The Vulkan scene pass flips UV.y when constructing its eye ray.
        c.y=-c.y;
#endif
        vec2 a=opts.xy;
        vec2 d=2.*uv-1.-c;
        vec2 side=1.-sign(d)*c;
        vec2 extra=max(abs(d)-a*opts.z*side,vec2(0.));
        vec2 b=(1.-a)/(side*(1.-opts.z)*(1.-opts.z));
        deriv=sqrt(a*a+4.*b*extra);
        vec2 mapped=(abs(d)-extra)/a+2.*extra/(a+deriv);
        at=.5+.5*(c+sign(d)*mapped);
    }
    return texture(scene,vec3(at,opts.w));
}
