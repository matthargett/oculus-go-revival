// Opposite horizon samples approximate a single diffuse bounce. On a
// locally flat surface their signed slopes cancel. At a concavity the
// nearer horizon contributes radiance and hides some of the ambient sky.
// Alpha encodes radial range in units of 10 m. RGB is display-compressed.
vec4 horizon(vec2 at, vec2 off, float radius, float depth) {
    vec4 a=textureLod(scene,vec3(at+off,opts.w),0.);
    vec4 b=textureLod(scene,vec3(at-off,opts.w),0.);
    vec2 rise=depth-vec2(a.a,b.a);
    vec2 sine=rise*inversesqrt(rise*rise+vec2(radius*radius));
    vec2 range=1.-smoothstep(vec2(.035),vec2(.155),abs(rise));
    float bend=max(0.,dot(sine,range)-.08);
    vec2 w=range*max(sine,vec2(0.))*(bend*.5);
    return vec4(a.rgb*a.rgb*w.x+b.rgb*b.rgb*w.y,w.x+w.y);
}

vec4 resolve(vec2 uv) {
    vec2 d=2.*uv-1.;
    float a=opts.y;
    vec2 derivative=sqrt(a*a+4.*(1.-a)*abs(d));
    vec2 at=.5+d/(a+derivative);
    vec4 p=texture(scene,vec3(at,opts.w));
    // Skip the six scene reads for sky and distant tiles. Fade the
    // effect out before the cut to avoid a visible ring on the floor.
    if (p.a>=.68) return vec4(p.rgb,1.);
    // Invert the local density derivative so equally distant samples
    // cover a consistent angle across the foveated image.
    vec2 stepUV=1./derivative;
#ifdef PRISM_VK
    stepUV.y=-stepUV.y;
#endif
    float z=max(.08,p.a);
    vec4 bounce=horizon(at,stepUV*vec2(.017,.003),.035*z,p.a)
               +horizon(at,stepUV*vec2(-.013,.028),.062*z,p.a)
               +horizon(at,stepUV*vec2(.034,.047),.116*z,p.a);
    bounce*=1.-smoothstep(.49,.68,p.a);
    vec3 albedo=p.rgb*p.rgb;
    vec3 lit=albedo*(1.-.105*bounce.a)+(.034+.36*albedo)*bounce.rgb;
    return vec4(sqrt(lit),1.);
}
