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
fn tile(p:vec3f,fade:f32) -> vec3f {
    let s=p.xz*1.45;
    let v=2.*fract(.5*(floor(s.x)+floor(s.y)));
    let g=abs(fract(s)-.5);
    let grout=1.-smoothstep(.482,.50,max(g.x,g.y));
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
fn contact(p:vec3f,c:vec3f,radius:f32) -> f32 {
    let v=c-p;
    let s=v-sun*max(0.,dot(v,sun));
    return min(.80,radius*radius*.75/dot(v,v))+.42*(1.-smoothstep(radius*.8,radius*1.7,length(s)));
}
@fragment fn shade(v:Vertex) -> @location(0) vec4f {
    var q=2.*v.uv-1.;
    q*=u.opts.y+(1.-u.opts.y)*abs(q);
    let t=u.tanEye[v.eye];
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
    hit = orb(ro,rd,vec3f(.47*u.anim.x,.64 + .19*u.anim.y,-2.95 + .30*u.anim.y),.145,hit);
    hit = orb(ro,rd,vec3f(-1.31 + .21*u.anim.z,.35 + .23*u.anim.w,-2.76),.101,hit);
    hit = orb(ro,rd,vec3f(1.37 - .19*u.anim.x,.83 + .15*u.anim.y,-3.18),.173,hit);
    let n=hit.n;
    let p=ro+rd*hit.t;
    let r=reflect(rd,n);
    let light=max(0.,dot(n,sun));
    let rim=pow(max(0.,1.+dot(rd,n)),4.);
    let env = room(select(r,rd,hit.id==0u && hit.t>10.));
    var col:vec3f;
    if(hit.id==0u && hit.t>=24.) {
        col = env;
    } else if(hit.id==0u) {
        let fade=1.-smoothstep(7.,24.,hit.t);
        let ao=contact(p,c0,.52)+contact(p,c1,.54)+contact(p,c2,.34)+contact(p,c3,.44);
        col=tile(p,fade)*max(.12,1.-ao);
        col+=.15*jade/(.3+dot(p-c1,p-c1))+.11*gold/(.3+dot(p-c0,p-c0));
        col *= vec3f(.51,.63,.84) + .76*gold/(1. + .23*dot(p.xz - c0.xz,p.xz - c0.xz));
        col = mix(env,col + .29*rim*env,fade);
    } else if(hit.id==1u) {
        var refl=env;
        if(r.y < -.01) { refl=tile(p+r*((ground-p.y)/r.y),smoothstep(.05,.22,-r.y)); }
        var other = Hit(vec3f(0),40.,0u);
        if (overlaps(p,r,c1,.89)) { other=prismHit(p,r,c1,b,.278,other); }
        if(other.id!=0u) { refl=jade*(.26+.9*max(0.,dot(other.n,sun))); }
        let bevel = max(0.,1. - abs(n.y));
        col = mix(vec3f(1.,.47,.12),vec3f(1.,.92,.72),.23 + rim*.62)
            * (.032 + refl*1.54 + .13*light + .065*bevel);
        col += .27*gold*max(0.,p.y + .62);
    } else if (hit.id==2u) {
        let center = select(c3,c1,p.x>0.);
        let size = select(.22,.278,p.x>0.);
        let h = (p.y - center.y)/size;
        let point = vec3f(-.35,.15,-1.4) - p;
        let fill = max(0.,dot(n,normalize(point)))/(1. + dot(point,point));
        let ridge = min(abs(h + .64),abs(h + .46)*2.);
        let glaze = mix(vec3f(.005,.038,.08),vec3f(.05,1.25,1.03),smoothstep(-1.,2.85,h));
        col = glaze*(.39 + .89*light + fill*2.1);
        col += vec3f(.085,.35,.53)*max(0.,n.x)*.7;
        col += .08*env + vec3f(.39*rim);
        col += gold*1.3*(1. - smoothstep(.02,.07,ridge));
        col += vec3f(1.,.92,.72)*.82*pow(max(0.,dot(r,normalize(point))),34.);
    } else {
        col = vec3f(.08,.21,.33)*(.15 + .68*light) + env*.44 + gold*rim;
        col += gold*1.85*(1. - smoothstep(.02,.115,abs(n.y)));
    }
    col+=vec3f(1.,.86,.64)*1.8*pow(max(0.,dot(r,sun)),80.);
    return vec4f(sqrt(col/(1.+col)),min(1.,hit.t*.1));
}
@fragment fn resolve(v:Vertex) -> @location(0) vec4f {
    let d=2.*v.uv-1.;
    let a=u.opts.y;
    let at=.5+d/(a+sqrt(a*a+4.*(1.-a)*abs(d)));
    let p=textureSample(scene,linearFilter,at,v.eye);
    var diffuse=vec3f(0);
    var shadow=0.;
    for(var i=1;i<=3;i+=2) {
        let offset=vec2f(-.005,.008)*f32(i*i);
        let q=textureSample(scene,linearFilter,at+offset,v.eye);
        let dz=p.a-q.a;
        let occ=smoothstep(.006,.04,dz)*(1.-smoothstep(.05,.18,dz));
        diffuse+=occ*q.rgb*q.rgb;
        shadow+=occ;
    }
    return vec4f(p.rgb*(1.-shadow*.134)+diffuse*.048,1.);
}
