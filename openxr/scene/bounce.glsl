// Opposite horizon samples approximate a single diffuse bounce. On a
// locally flat surface their signed slopes cancel. At a concavity the
// nearer horizon contributes radiance and hides some of the ambient sky.
// Alpha encodes radial range in units of 10 m. RGB is display-compressed.
vec4 horizon(int view, vec2 at, vec2 off, float radius, float depth) {
    vec4 a=textureLod(scene,vec3(at+off,view),0.);
    vec4 b=textureLod(scene,vec3(at-off,view),0.);
    vec2 rise=depth-vec2(a.a,b.a);
    vec2 sine=rise*inversesqrt(rise*rise+vec2(radius*radius));
    vec2 range=1.-smoothstep(vec2(.035),vec2(.155),abs(rise));
    float bend=max(0.,dot(sine,range)-.08);
    vec2 w=range*max(sine,vec2(0.))*(bend*.5);
    return vec4(a.rgb*a.rgb*w.x+b.rgb*b.rgb*w.y,w.x+w.y);
}

vec4 bounceAt(vec2 at, int view) {
    vec4 p=texture(scene,vec3(at,view));
    if (p.a>=.68) return vec4(p.rgb,1.);
    vec2 deriv=vec2(1.);
    if (opts.x<1.) {
        vec4 t=tanEye[view];
        vec2 c= -(t.xz+t.yw)/(t.yw-t.xz);
#ifdef PRISM_VK
        c.y=-c.y;
#endif
        vec2 d=2.*at-1.-c;
        vec2 side=1.-sign(d)*c;
        vec2 x=max(abs(d)/side-opts.z,vec2(0.));
        deriv=opts.xy+2.*(1.-opts.xy)*x/((1.-opts.z)*(1.-opts.z));
    }
    // Invert the local density derivative so equally distant samples
    // cover a consistent angle across the foveated image.
    vec2 stepUV=1./deriv;
#ifdef PRISM_VK
    stepUV.y=-stepUV.y;
#endif
    float z=max(.08,p.a);
    vec4 bounce=horizon(view,at,stepUV*vec2(.017,.003),.035*z,p.a)
               +horizon(view,at,stepUV*vec2(-.013,.028),.062*z,p.a)
               +horizon(view,at,stepUV*vec2(.034,.047),.116*z,p.a);
    bounce*=1.-smoothstep(.49,.68,p.a);
    vec3 albedo=p.rgb*p.rgb;
    vec3 lit=albedo*(1.-.105*bounce.a)+(.034+.36*albedo)*bounce.rgb;
    return vec4(sqrt(lit),1.);
}
