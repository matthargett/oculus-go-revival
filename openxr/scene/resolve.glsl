// Inverse of the separable lens-density map. Depth is stored in alpha
// in the intermediate texture only. Sample nearby foreground taps for
// short screen-space shadows and a little color bleeding at silhouettes.
vec2 source(vec2 uv) {
    vec2 d=2.*uv-1.;
    float a=opts.y;
    return .5 + d/(a+sqrt(a*a+4.*(1.-a)*abs(d)));
}
vec4 resolve(vec2 uv) {
    vec2 at=source(uv);
    vec4 p=texture(scene,vec3(at,opts.w));
    vec3 diffuse=vec3(0);
    float shadow=0.;
    for (int i=1;i<=3;i+=2) {
        vec2 off = vec2(-.005,.008)*float(i*i);
#ifdef PRISM_VK
        off.y = -off.y;
#endif
        vec4 q=texture(scene,vec3(at+off,opts.w));
        float dz=p.a-q.a;
        float occ=smoothstep(.006,.04,dz)*(1.-smoothstep(.05,.18,dz));
        diffuse += occ*q.rgb*q.rgb;
        shadow += occ;
    }
    return vec4(p.rgb*(1.-shadow*.134)+diffuse*.048,1.);
}
