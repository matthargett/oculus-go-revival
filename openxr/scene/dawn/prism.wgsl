// Prism's WGSL port. The vertex stage exposes the eye as a flat varying.
// The GLES multiview adapter maps the instance input to gl_ViewID_OVR.
struct Frame {
    eye:array<vec4f,2>, rot:array<vec4f,2>, tanEye:array<vec4f,2>, anim:vec4f, opts:vec4f,
}
@group(0) @binding(0) var<uniform> u:Frame;
@group(0) @binding(1) var scene:texture_2d_array<f32>;
@group(0) @binding(2) var linearFilter:sampler;

struct Vertex {
    @builtin(position) clip:vec4f, @location(0) uv:vec2f, @location(1) @interpolate(flat,either) eye:u32,
}
fn fullscreen(id:u32, eye:u32) -> Vertex {
    let uv=vec2f(f32((id << 1u) & 2u), f32(id & 2u));
    // WebGPU's first row maps to y=0 in the backend GL texture.
    return Vertex(vec4f(uv*vec2f(2,-2)+vec2f(-1,1),0,1),uv,eye);
}
@vertex fn vs(@builtin(vertex_index) id:u32,@builtin(instance_index) eye:u32) -> Vertex {
    return fullscreen(id,eye);
}
@vertex fn warp(@builtin(vertex_index) id:u32) -> Vertex {
    return fullscreen(id,u32(u.opts.w));
}
fn spin(cs:vec2f) -> mat2x2f { return mat2x2f(cs.x,cs.y,-cs.y,cs.x); }
fn rotate(q:vec4f,p:vec3f) -> vec3f {
    let r=cross(q.xyz,p);
    return p+2.0*(q.w*r+cross(q.xyz,r));
}
const ground = -1.32;
const sun = vec3f(-.490,.837,.241);
const gold = vec3f(1.,.56,.22);
const jade = vec3f(.11,.75,.69);
const tilt = mat2x2f(.94,.342,-.342,.94);
struct Hit { n:vec3f,t:f32,id:u32 }
fn xz(p:vec3f,t:mat2x2f) -> vec3f {
    let a=t*p.xz;
    return vec3f(a.x,p.y,a.y);
}
fn overlaps(ro:vec3f,rd:vec3f,center:vec3f,radius:f32) -> bool {
    let v = center - ro;
    let z = dot(rd,v);
    return z>0. && dot(v,v)<z*z + radius*radius;
}
fn cube(ro:vec3f,rd:vec3f,pos:vec3f,turn:mat2x2f,b:f32,hit:Hit) -> Hit {
    let pp=xz(ro-pos,turn);
    let dd=xz(rd,turn);
    let p=vec3f(tilt*pp.xy,pp.z);
    let d=vec3f(tilt*dd.xy,dd.z);
    let inv=1.0/d;
    let mid= -p*inv;
    let r=b*abs(inv);
    let a=mid-r;
    let f=mid+r;
    let t=max(a.x,max(a.y,a.z));
    if (t>0. && t<hit.t && t<min(f.x,min(f.y,f.z))) {
        let x=p+t*d;
        let n=normalize(x-clamp(x,vec3f(-b+.025),vec3f(b-.025)));
        return Hit(xz(vec3f(n.xy*tilt,n.z),transpose(turn)),t,1u);
    }
    return hit;
}
fn prismHit(ro:vec3f,rd:vec3f,pos:vec3f,turn:mat2x2f,size:f32,hit:Hit) -> Hit {
    let p=xz(ro-pos,turn);
    let d=xz(rd,turn);
    let n0=vec3f(0,.31623,.94868);
    let n1=vec3f(.82158,.31623,-.47434);
    let n2=vec3f(-.82158,.31623,-.47434);
    let n3=vec3f(0,-1,0);
    let den=vec4f(dot(d,n0),dot(d,n1),dot(d,n2),-d.y);
    let t=(size-vec4f(dot(p,n0),dot(p,n1),dot(p,n2),-p.y))/den;
    let nearT=select(t,vec4f(-50),den>vec4f(0));
    let farT=select(t,vec4f(50),den<vec4f(0));
    let lo=max(max(nearT.x,nearT.y),max(nearT.z,nearT.w));
    if(lo>0. && lo<hit.t && lo<min(min(farT.x,farT.y),min(farT.z,farT.w))) {
        let n=select(select(select(n3,n2,lo==nearT.z),n1,lo==nearT.y),n0,lo==nearT.x);
        return Hit(xz(n,transpose(turn)),lo,2u);
    }
    return hit;
}
// Box-filter the checker and its seams across the projected ray footprint.
fn tileIntegral(s:vec2f) -> vec2f {
    return 1.-abs(2.*fract(.5*s)-1.);
}
fn tile(p:vec3f,fade:f32,span:vec2f) -> vec3f {
    let s=p.xz*1.45;
    let radius=.5*span;
    let rows=(tileIntegral(s+radius)-tileIntegral(s-radius))/span;
    let v=.5-.5*rows.x*rows.y;
    let edge=.5-abs(fract(s)-.5);
    let line0=saturate((radius+.009-edge)/span)-saturate((radius-.009-edge)/span);
    let line=mix(line0,vec2f(.018),smoothstep(vec2f(.3),vec2f(1.),span));
    let grout=(1.-line.x)*(1.-line.y);
    let check=mix(.48,mix(.08,.92,v)*(.55+.45*grout),fade);
    return mix(vec3f(.003,.014,.048),vec3f(.42,.52,.58),check);
}
fn room(d:vec3f) -> vec3f {
    let a = atan2(d.x, -d.z);
    let y = d.y;
    let arc = abs(fract(a*2.55 + .5) - .5);
    let arch = max(arc - .44, length(vec2f(arc,max(0.,(y - .22)*2.9))) - .44);
    let edge = abs(arch);
    var col = vec3f(.006,.012,.043) + vec3f(.07,.18,.26)*pow(max(0.,1. - abs(y - .23)),8.);
    let glow = 1./(1. + 230.*y*y);
    col += vec3f(.85,.29,.13)*glow;
    let cell = vec2f(a*31.,y*35.);
    let xi = floor(cell);
    let star = fract(dot(fract(xi*vec2f(.317,.473)),xi + vec2f(.31,.17)));
    col += vec3f(.86*step(.78,star)*(1. - smoothstep(.0,.18,length(fract(cell) - .5))));
    let window = 1. - smoothstep(.0,.013,arch);
    let trim = vec3f(.018,.027,.056) + .06*vec3f(.21,.47,1.)*smoothstep(.4,.82,y);
    col = mix(trim,col,max(window,smoothstep(.40,.41,y)));
    col += gold*1.7*(1. - smoothstep(.0,.018,edge));
    col += vec3f(.15,.65,1.)*.14/(1. + 310.*edge*edge);
    let ring = min(abs(y - .425),abs(y - .47)*2.);
    col += gold*1.85*(1. - smoothstep(.0,.009,ring)) + vec3f(.14,.4,.9)*.18/(1. + 450.*ring*ring);
    col += vec3f(.05,.64,.9)*smoothstep(.81,.84,y);
    return col + vec3f(3.6,2.4,1.4)*pow(max(0.,dot(d,sun)),32.);
}
fn orb(o:vec3f,d:vec3f,pos:vec3f,rad:f32,hit:Hit) -> Hit {
    let to = pos - o;
    let t = dot(to,d);
    let r = d*t - to;
    let delta = rad*rad - dot(r,r);
    if (delta>0.) {
        let z = sqrt(delta);
        if (t - z>0. && t - z<hit.t) {
            return Hit((r - d*z)/rad,t - z,3u);
        }
    }
    return hit;
}
// Two distant disks. Keep these directions in tracking space for both eyes.
const blue:vec3f = vec3f(.6772,.6791,-.2831);
const amber:vec3f = vec3f(1.75,.60,.185);
const ice:vec3f = vec3f(.14,.64,1.83);

// Project a tilted box onto the plane perpendicular to the light. Its six
// silhouette edges are the supports normal to cross(light, local axis).
fn boxShadow(v:vec3f, l:vec3f, spinXZ:mat2x2f, b:f32) -> f32 {
    let x:vec2f=spinXZ*v.xz;
    let y:vec2f=spinXZ*l.xz;
    let p:vec3f=vec3f(tilt*vec2f(x.x,v.y),x.y);
    let d:vec3f=vec3f(tilt*vec2f(y.x,l.y),y.y);
    let dist:vec3f=abs(cross(p,d))-b*(abs(d.yzx)+abs(d.zxy));
    let edge:vec3f=dist*inverseSqrt(max(vec3f(.0001),1.-d*d));
    let z:f32=dot(v,l);
    let pen:f32=.012+.095*max(0.,z-b);
    return smoothstep(.0,b,z)*(1.-smoothstep(-pen,pen,max(edge.x,max(edge.y,edge.z))));
}

// Clip the ray to the four faces. Expanded and contracted half-spaces
// approximate the area of the light visible across the penumbra.
fn pyramidShadow(v:vec3f, l:vec3f, spinXZ:mat2x2f, size:f32) -> f32 {
    let x:vec2f=spinXZ*v.xz;
    let y:vec2f=spinXZ*l.xz;
    let nx:vec3f=vec3f(0.,.82158,-.82158);
    let nz:vec3f=vec3f(.94868,-.47434,-.47434);
    let den:vec3f=nx*y.x+nz*y.y+vec3f(.31623*l.y);
    let num:vec3f=nx*x.x+nz*x.y+vec3f(size+.31623*v.y);
    let t:vec3f=num*sign(den)/max(abs(den),vec3f(.0001));
    var lo:vec3f=select(t,vec3f(-40.),den>=vec3f(0.));
    var hi:vec3f=select(t,vec3f(40.),den<vec3f(0.));
    let nearHit:f32=max(max(0.,(v.y-size)/l.y),max(lo.x,max(lo.y,lo.z)));
    let farHit:f32=min(hi.x,min(hi.y,hi.z));
    let pen:f32=.026+.20*nearHit;
    return smoothstep(-pen,pen,farHit-nearHit);
}

// Integral of a directional shadow volume along a finite camera ray.
// Project out the light axis, solve the cylinder chord and clip it to
// [camera, surface] and the caster's rear half-space. Round proxies keep
// the fog evaluation inexpensive. Surface shadows use the actual solids.
fn chord(v:vec3f, rd:vec3f, l:vec3f, endT:f32, radius:f32) -> f32 {
    let k:f32=dot(rd,l);
    let z:f32=dot(v,l);
    let perpendicular:vec3f=rd-l*k;
    let a:f32=max(.0001,1.-k*k);
    let mid:f32=dot(v,perpendicular)/a;
    let closest:vec3f=v-z*l-mid*perpendicular;
    let halfT:f32=sqrt(max(0.,(radius*radius-dot(closest,closest))/a));
    let cap:f32=z/select(max(.0001,k),min(-.0001,k),k<0.);
    var lo:f32=max(0.,mid-halfT);
    var hi:f32=min(endT,mid+halfT);
    if (k<0.) { lo=max(lo,cap); } else { hi=min(hi,cap); }
    return max(0.,hi-lo);
}
fn ballShadow(v:vec3f, l:vec3f, radius:f32) -> f32 {
    let t:f32=dot(v,l);
    let pen:f32=.018+.077*max(t,0.);
    return step(0.,t)*(1.-smoothstep(radius-pen,radius+pen,length(v-l*t)));
}

// Return diffuse, specular and in-scattered light separately so the
// material model can tint them differently. Two calls with constant
// directions avoid dynamic indexing and an expensive loop on A530.
fn beam(l:vec3f, ro:vec3f, rd:vec3f, r:vec3f, endT:f32,
          surface:vec3f, normal:vec3f, material:f32,
          c0:vec3f, c1:vec3f, c2:vec3f, c3:vec3f, o0:vec3f, o1:vec3f, o2:vec3f,
          a:mat2x2f, b:mat2x2f) -> vec3f {
    var occ:f32=0.;
    if (surface.z > -7. && surface.z < 1. && abs(surface.x)<5.) {
        let s0:f32=boxShadow(c0-surface,l,a,.405);
        var s1:f32=pyramidShadow(c1-surface,l,b,.278);
        let s2:f32=boxShadow(c2-surface,l,b,.25);
        var s3:f32=pyramidShadow(c3-surface,l,a,.22);
        // The two pyramids are convex. A front-lit face cannot
        // shadow itself, even when the ray grazes an edge.
        if (material==2. && surface.x>0.) { s1=0.; }
        if (material==2. && surface.x<0.) { s3=0.; }
        occ=max(max(s0,s1),max(s2,s3));
        occ=max(occ,max(ballShadow(o0-surface,l,.145),
                  max(ballShadow(o1-surface,l,.101),ballShadow(o2-surface,l,.173))));
    }
    let spec:f32=max(0.,dot(r,l));
    let lost:f32=chord(c0-ro,rd,l,endT,.49)+chord(c1-ro,rd,l,endT,.43)
              +chord(c2-ro,rd,l,endT,.31)+chord(c3-ro,rd,l,endT,.34);
    let phase:f32=.54+1.8*pow(max(0.,dot(rd,l)),4.);
    return vec3f(max(0.,dot(normal,l))*(1.-occ),pow(spec,70.)*1.9,
                phase*max(0.,endT-1.7*lost));
}

@fragment fn shade(v:Vertex) -> @location(0) vec4f {
    var q=2.*v.uv-1.;
    let t=u.tanEye[v.eye];
    if (u.opts.x<1.) {
        let c= -(t.xz+t.yw)/(t.yw-t.xz);
        let d=q-c;
        let side=1.-sign(d)*c;
        let x=max(abs(d)-u.opts.z*side,vec2f(0.))/(1.-u.opts.z);
        q=c+u.opts.xy*d+sign(d)*(1.-u.opts.xy)*x*x/side;
    }
    let slope=mix(t.xz,t.yw,q*.5+.5);
    let ro=u.eye[v.eye].xyz;
    let rd=normalize(rotate(u.rot[v.eye],vec3f(slope,-1)));
    let c0=vec3f(-.64,-.43+.18*u.anim.w,-2.55);
    let c1=vec3f(.64,-.64-.14*u.anim.w,-2.15);
    let c2=vec3f(1.79,-.23+.25*u.anim.y,-3.26);
    let c3=vec3f(-1.96,-.59-.12*u.anim.y,-3.42);
    let a=spin(u.anim.xy);
    let b=spin(u.anim.zw);
    let tf=(ground-ro.y)/rd.y;
    var hit=Hit(vec3f(0,1,0),select(30.,min(tf,30.),tf>0.),0u);
    if (overlaps(ro,rd,c0,.71)) { hit=cube(ro,rd,c0,a,.405,hit); }
    if (overlaps(ro,rd,c1,.89)) { hit=prismHit(ro,rd,c1,b,.278,hit); }
    if (overlaps(ro,rd,c2,.44)) { hit=cube(ro,rd,c2,b,.25,hit); }
    if (overlaps(ro,rd,c3,.71)) { hit=prismHit(ro,rd,c3,a,.22,hit); }
    let o0:vec3f=vec3f(.47*u.anim.x,.64+.19*u.anim.y,-2.95+.30*u.anim.y);
    let o1:vec3f=vec3f(-1.31+.21*u.anim.z,.35+.23*u.anim.w,-2.76);
    let o2:vec3f=vec3f(1.37-.19*u.anim.x,.83+.15*u.anim.y,-3.18);
    hit=orb(ro,rd,o0,.145,hit);
    hit=orb(ro,rd,o1,.101,hit);
    hit=orb(ro,rd,o2,.173,hit);
    let id:f32=f32(hit.id);
    let n:vec3f=hit.n;
    let p:vec3f=ro+rd*hit.t;
    let r:vec3f=reflect(rd,n);
    let rim:f32=pow(max(0.,1.+dot(rd,n)),4.);
    let env:vec3f=room(select(r,rd,id==0. && hit.t>10.));

    // Reuse the lighting evaluation for the reflected receiver. A ray
    // that misses the sculpture continues into the pavilion.
    var surface:vec3f=p;
    var normal:vec3f=n;
    var material:f32=id;
    if (id==1.) {
        let floorT:f32=select(40.,(ground-p.y)/r.y,r.y < -.01);
        var other=Hit(vec3f(0.,1.,0.),min(floorT,24.),0u);
        if (overlaps(p,r,c1,.89)) { other=prismHit(p,r,c1,b,.278,other); }
        if (overlaps(p,r,c3,.71)) { other=prismHit(p,r,c3,a,.22,other); }
        surface = p+r*other.t;
        normal = other.n;
        material=f32(other.id);
    }
    let span=max(vec2f(.0001),1.45*fwidth(surface.xz));
    let endT:f32=min(hit.t,5.5);
    let key:vec3f=beam(sun,ro,rd,r,endT,surface,normal,material,c0,c1,c2,c3,o0,o1,o2,a,b);
    let fill:vec3f=beam(blue,ro,rd,r,endT,surface,normal,material,c0,c1,c2,c3,o0,o1,o2,a,b);
    let radiance:vec3f=vec3f(.10,.128,.175)+amber*key.x+ice*fill.x;
    let specular:vec3f=amber*key.y+ice*fill.y;
    let scatter:vec3f=amber*key.z+ice*fill.z;
    var col:vec3f;
    if (id==0. && hit.t>=24.) {
        col=env;
    } else if (id==0.) {
        let fade:f32=1.-smoothstep(7.,24.,hit.t);
        let occlusion:f32=1.-.17/(.24+dot(p-c0,p-c0))-.155/(.23+dot(p-c1,p-c1));
        col=tile(p,fade,span)*radiance*max(.26,occlusion);
        col=mix(env,col+.29*rim*env,fade);
    } else if (id==1.) {
        var refl:vec3f=env;
        if (r.y < -.01) { refl=mix(env,tile(surface,1.,span)*radiance,smoothstep(.05,.22,-r.y)); }
        if (material==2.) { refl=jade*radiance; }
        let bevel:f32=max(0.,1.-abs(n.y));
        col=mix(vec3f(1.,.62,.28),vec3f(1.,.95,.84),.29+rim*.61)
            *(.034+refl*1.5+.065*bevel);
        col+=.18*gold*max(0.,p.y+.62);
    } else if (id==2.) {
        let center:vec3f=select(c3,c1,p.x>0.);
        let size:f32=select(.22,.278,p.x>0.);
        let h:f32=(p.y-center.y)/size;
        let ridge:f32=min(abs(h+.64),abs(h+.46)*2.);
        let glaze:vec3f=mix(vec3f(.008,.041,.09),vec3f(.08,1.42,1.14),smoothstep(-1.,2.85,h));
        col=glaze*(radiance+.20)+.105*env+vec3f(.39*rim);
        col+=gold*1.3*(1.-smoothstep(.02,.07,ridge));
    } else {
        col=vec3f(.08,.21,.33)*radiance+env*.44+gold*rim;
        col+=gold*1.85*(1.-smoothstep(.02,.115,abs(n.y)));
    }
    col=(col+specular)*exp(-.038*endT)+.020*scatter;
    return vec4f(sqrt(col/(1.+col)),min(1.,hit.t*.1));
}

// Opposite horizon samples approximate a single diffuse bounce. On a
// locally flat surface their signed slopes cancel. At a concavity the
// nearer horizon contributes radiance and hides some of the ambient sky.
// Alpha encodes radial range in units of 10 m. RGB is display-compressed.
fn horizon(view:u32, at:vec2f, off:vec2f, radius:f32, depth:f32) -> vec4f {
    let a:vec4f=textureSampleLevel(scene,linearFilter,at+off,i32(view),0.);
    let b:vec4f=textureSampleLevel(scene,linearFilter,at-off,i32(view),0.);
    let rise:vec2f=depth-vec2f(a.a,b.a);
    let sine:vec2f=rise*inverseSqrt(rise*rise+vec2f(radius*radius));
    let range:vec2f=1.-smoothstep(vec2f(.035),vec2f(.155),abs(rise));
    let bend:f32=max(0.,dot(sine,range)-.08);
    let w:vec2f=range*max(sine,vec2f(0.))*(bend*.5);
    return vec4f(a.rgb*a.rgb*w.x+b.rgb*b.rgb*w.y,w.x+w.y);
}

@fragment fn bounceAt(v:Vertex) -> @location(0) vec4f {
    let at=v.uv;
    let p:vec4f=textureSample(scene,linearFilter,at,i32(v.eye));
    if (p.a>=.68) { return vec4f(p.rgb,1.); }
    var deriv=vec2f(1.);
    if (u.opts.x<1.) {
        let t=u.tanEye[v.eye];
        let c= -(t.xz+t.yw)/(t.yw-t.xz);
        let d=2.*at-1.-c;
        let side=1.-sign(d)*c;
        let x=max(abs(d)/side-u.opts.z,vec2f(0.));
        deriv=u.opts.xy+2.*(1.-u.opts.xy)*x/((1.-u.opts.z)*(1.-u.opts.z));
    }
    // Invert the local density derivative so equally distant samples
    // cover a consistent angle across the foveated image.
    let stepUV:vec2f=1./deriv;
    let z:f32=max(.08,p.a);
    var bounce:vec4f=horizon(v.eye,at,stepUV*vec2f(.017,.003),.035*z,p.a)
               +horizon(v.eye,at,stepUV*vec2f(-.013,.028),.062*z,p.a)
               +horizon(v.eye,at,stepUV*vec2f(.034,.047),.116*z,p.a);
    bounce*=1.-smoothstep(.49,.68,p.a);
    let albedo:vec3f=p.rgb*p.rgb;
    let lit:vec3f=albedo*(1.-.105*bounce.a)+(.034+.36*albedo)*bounce.rgb;
    return vec4f(sqrt(lit),1.);
}

@fragment fn resolve(v:Vertex) -> @location(0) vec4f {
    let uv=v.uv;
    var at=uv;
    var deriv=vec2f(1.);
    if (u.opts.x<1.) {
        let t=u.tanEye[v.eye];
        let c= -(t.xz+t.yw)/(t.yw-t.xz);
        let a=u.opts.xy;
        let d=2.*uv-1.-c;
        let side=1.-sign(d)*c;
        let extra=max(abs(d)-a*u.opts.z*side,vec2f(0.));
        let b=(1.-a)/(side*(1.-u.opts.z)*(1.-u.opts.z));
        deriv=sqrt(a*a+4.*b*extra);
        let mapped=(abs(d)-extra)/a+2.*extra/(a+deriv);
        at=.5+.5*(c+sign(d)*mapped);
    }
    return textureSample(scene,linearFilter,at,i32(v.eye));
}
