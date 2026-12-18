// A miniature kinetic sculpture. All coordinates are in meters, relative
// to the LOCAL tracking origin. The two eyes share scene time and lights.
mat2 spin(vec2 cs) { return mat2(cs.x, cs.y, -cs.y, cs.x); }
vec3 rotate(vec4 q, vec3 p) {
    vec3 r = cross(q.xyz, p);
    return p + 2.0 * (q.w * r + cross(q.xyz, r));
}
const float ground = -1.32;
const vec3 sun = vec3(-.490, .837, .241);
const vec3 gold = vec3(1.0,.56,.22), jade = vec3(.11,.75,.69);

// Reject most rays before rotating into local space or intersecting faces.
bool overlaps(vec3 ro, vec3 rd, vec3 center, float radius) {
    vec3 v = center-ro;
    float z = dot(rd,v);
    return z>0. && dot(v,v)<z*z+radius*radius;
}

void cube(vec3 ro, vec3 rd, vec3 pos, mat2 turn, float b, inout vec4 hit, inout float id) {
    vec3 p = ro-pos, d = rd;
    p.xz = turn*p.xz; d.xz = turn*d.xz;
    p.xy = mat2(.94,.342,-.342,.94)*p.xy;
    d.xy = mat2(.94,.342,-.342,.94)*d.xy;
    vec3 inv = 1.0/d;
    vec3 mid = -p*inv, r = b*abs(inv);
    vec3 a = mid-r, f = mid+r;
    float t = max(a.x,max(a.y,a.z));
    if (t > 0.0 && t < hit.w && t < min(f.x,min(f.y,f.z))) {
        vec3 x = p+t*d;
        vec3 n = normalize(x-clamp(x, -b+.025, b-.025));
        n.xy = n.xy * mat2(.94,.342,-.342,.94);
        n.xz = n.xz * turn;
        hit = vec4(n,t); id = 1.0;
    }
}

// Intersect four half spaces. Three slanted faces meet above a flat base.
void prismHit(vec3 ro, vec3 rd, vec3 pos, mat2 turn, float size, inout vec4 hit, inout float id) {
    vec3 p = ro-pos, d = rd;
    p.xz = turn*p.xz; d.xz = turn*d.xz;
    const vec3 n0=vec3(0,.31623,.94868), n1=vec3(.82158,.31623,-.47434),
               n2=vec3(-.82158,.31623,-.47434), n3=vec3(0,-1,0);
    vec4 den = vec4(dot(d,n0),dot(d,n1),dot(d,n2),-d.y);
    vec4 t = (size-vec4(dot(p,n0),dot(p,n1),dot(p,n2),-p.y))/den;
    vec4 nearT = mix(t,vec4(-50),greaterThan(den,vec4(0)));
    vec4 farT = mix(t,vec4(50),lessThan(den,vec4(0)));
    float lo = max(max(nearT.x,nearT.y),max(nearT.z,nearT.w));
    if (lo > 0.0 && lo < hit.w && lo < min(min(farT.x,farT.y),min(farT.z,farT.w))) {
        vec3 n = lo==nearT.x ? n0 : lo==nearT.y ? n1 : lo==nearT.z ? n2 : n3;
        n.xz = n.xz * turn;
        hit = vec4(n,lo); id = 2.0;
    }
}

// Integral of an alternating +/-1 tile row. Subtract the endpoints
// of the ray footprint to filter across any number of cells at grazing angles.
vec2 tileIntegral(vec2 s) {
    return 1.-abs(2.*fract(.5*s)-1.);
}
vec3 tile(vec3 p, float fade, vec2 span) {
    vec2 s = p.xz*1.45;
    vec2 radius = .5*span;
    vec2 rows = (tileIntegral(s+radius)-tileIntegral(s-radius))/span;
    float v = .5-.5*rows.x*rows.y;
    // Integrate the thin dark seams too, fading to their mean coverage.
    vec2 edge = .5-abs(fract(s)-.5);
    vec2 line = clamp((radius+.009-edge)/span,0.,1.)-clamp((radius-.009-edge)/span,0.,1.);
    line = mix(line,vec2(.018),smoothstep(vec2(.3),vec2(1.),span));
    float grout = (1.-line.x)*(1.-line.y);
    float check = mix(.48, mix(.08,.92,v)*(.55+.45*grout), fade);
    return mix(vec3(.003,.014,.048),vec3(.42,.52,.58),check);
}
// Night pavilion. Narrow window frames and two warm light strips
// remain visible in reflected rays, even beyond either eye's FoV.
vec3 room(vec3 d) {
    float a = atan(d.x,-d.z);
    float y = d.y;
    float arc = abs(fract(a*2.55+.5)-.5);
    float arch = max(arc-.44, length(vec2(arc,max(0.,(y-.22)*2.9)))-.44);
    float edge = abs(arch);
    vec3 col = vec3(.006,.012,.043) + vec3(.07,.18,.26)*pow(max(0.,1.-abs(y-.23)),8.);
    float glow = 1./(1.+230.*y*y);
    col += vec3(.85,.29,.13)*glow;
    vec2 cell = vec2(a*31.,y*35.);
    vec2 xi = floor(cell);
    float star = fract(dot(fract(xi*vec2(.317,.473)),xi+vec2(.31,.17)));
    col += .86*step(.78,star)*(1.-smoothstep(.0,.18,length(fract(cell)-.5)));
    float window = 1.-smoothstep(.0,.013,arch);
    vec3 trim = vec3(.018,.027,.056)+.06*vec3(.21,.47,1.)*smoothstep(.4,.82,y);
    col = mix(trim,col,max(window,smoothstep(.40,.41,y)));
    col += gold*1.7*(1.-smoothstep(.0,.018,edge));
    col += vec3(.15,.65,1.)*.14/(1.+310.*edge*edge);
    float ring = min(abs(y-.425),abs(y-.47)*2.);
    col += gold*1.85*(1.-smoothstep(.0,.009,ring)) + vec3(.14,.4,.9)*.18/(1.+450.*ring*ring);
    col += vec3(.05,.64,.9)*smoothstep(.81,.84,y);
    return col+vec3(3.6,2.4,1.4)*pow(max(0.,dot(d,sun)),32.);
}

void orb(vec3 o,vec3 d,vec3 pos,float rad,inout vec4 hit,inout float id) {
    vec3 to=pos-o;
    float t=dot(to,d);
    vec3 r=d*t-to;
    float delta=rad*rad-dot(r,r);
    if (delta>0.) {
        float z=sqrt(delta);
        if (t-z>0. && t-z<hit.w) {
            hit=vec4((r-d*z)/rad,t-z);
            id=3.;
        }
    }
}

const mat2 tilt=mat2(.94,.342,-.342,.94);
// Two distant disks. Keep these directions in tracking space for both eyes.
const vec3 blue = vec3(.6772,.6791,-.2831);
const vec3 amber = vec3(1.75,.60,.185);
const vec3 ice = vec3(.14,.64,1.83);

// Project a tilted box onto the plane perpendicular to the light. Its six
// silhouette edges are the supports normal to cross(light, local axis).
float boxShadow(vec3 v, vec3 l, mat2 spinXZ, float b) {
    vec2 x = spinXZ*v.xz;
    vec2 y = spinXZ*l.xz;
    vec3 p = vec3(tilt*vec2(x.x,v.y),x.y);
    vec3 d = vec3(tilt*vec2(y.x,l.y),y.y);
    vec3 dist = abs(cross(p,d))-b*(abs(d.yzx)+abs(d.zxy));
    vec3 edge = dist*inversesqrt(max(vec3(.0001),1.-d*d));
    float z = dot(v,l);
    float pen = .012+.095*max(0.,z-b);
    return smoothstep(.0,b,z)*(1.-smoothstep(-pen,pen,max(edge.x,max(edge.y,edge.z))));
}

// Clip the ray to the four faces. Expanded and contracted half-spaces
// approximate the area of the light visible across the penumbra.
float pyramidShadow(vec3 v, vec3 l, mat2 spinXZ, float size) {
    vec2 x = spinXZ*v.xz;
    vec2 y = spinXZ*l.xz;
    vec3 nx = vec3(0.,.82158,-.82158);
    vec3 nz = vec3(.94868,-.47434,-.47434);
    vec3 den = nx*y.x+nz*y.y+vec3(.31623*l.y);
    vec3 num = nx*x.x+nz*x.y+vec3(size+.31623*v.y);
    vec3 t = num*sign(den)/max(abs(den),vec3(.0001));
    vec3 lo = mix(t,vec3(-40.),greaterThanEqual(den,vec3(0.)));
    vec3 hi = mix(t,vec3(40.),lessThan(den,vec3(0.)));
    float nearHit = max(max(0.,(v.y-size)/l.y),max(lo.x,max(lo.y,lo.z)));
    float farHit = min(hi.x,min(hi.y,hi.z));
    float pen = .026+.20*nearHit;
    return smoothstep(-pen,pen,farHit-nearHit);
}

// Integral of a directional shadow volume along a finite camera ray.
// Project out the light axis, solve the cylinder chord and clip it to
// [camera, surface] and the caster's rear half-space. Round proxies keep
// the fog evaluation inexpensive. Surface shadows use the actual solids.
float chord(vec3 v, vec3 rd, vec3 l, float endT, float radius) {
    float k = dot(rd,l);
    float z = dot(v,l);
    vec3 perpendicular = rd-l*k;
    float a = max(.0001,1.-k*k);
    float mid = dot(v,perpendicular)/a;
    vec3 closest = v-z*l-mid*perpendicular;
    float halfT = sqrt(max(0.,(radius*radius-dot(closest,closest))/a));
    float cap = z/(k<0. ? min(-.0001,k) : max(.0001,k));
    float lo = max(0.,mid-halfT);
    float hi = min(endT,mid+halfT);
    if (k<0.) lo=max(lo,cap);
    else hi=min(hi,cap);
    return max(0.,hi-lo);
}
float ballShadow(vec3 v, vec3 l, float radius) {
    float t=dot(v,l);
    float pen=.018+.077*max(t,0.);
    return step(0.,t)*(1.-smoothstep(radius-pen,radius+pen,length(v-l*t)));
}

// Return diffuse, specular and in-scattered light separately so the
// material model can tint them differently. Two calls with constant
// directions avoid dynamic indexing and an expensive loop on A530.
vec3 beam(vec3 l, vec3 ro, vec3 rd, vec3 r, float endT,
          vec3 surface, vec3 normal, float material,
          vec3 c0, vec3 c1, vec3 c2, vec3 c3, vec3 o0, vec3 o1, vec3 o2,
          mat2 a, mat2 b) {
    float occ = 0.;
    if (surface.z > -7. && surface.z < 1. && abs(surface.x)<5.) {
        float s0=boxShadow(c0-surface,l,a,.405);
        float s1=pyramidShadow(c1-surface,l,b,.278);
        float s2=boxShadow(c2-surface,l,b,.25);
        float s3=pyramidShadow(c3-surface,l,a,.22);
        // The two pyramids are convex. A front-lit face cannot
        // shadow itself, even when the ray grazes an edge.
        if (material==2. && surface.x>0.) s1=0.;
        if (material==2. && surface.x<0.) s3=0.;
        occ=max(max(s0,s1),max(s2,s3));
        occ=max(occ,max(ballShadow(o0-surface,l,.145),
                  max(ballShadow(o1-surface,l,.101),ballShadow(o2-surface,l,.173))));
    }
    float spec = max(0.,dot(r,l));
    float lost=chord(c0-ro,rd,l,endT,.49)+chord(c1-ro,rd,l,endT,.43)
              +chord(c2-ro,rd,l,endT,.31)+chord(c3-ro,rd,l,endT,.34);
    float phase=.54+1.8*pow(max(0.,dot(rd,l)),4.);
    return vec3(max(0.,dot(normal,l))*(1.-occ),pow(spec,70.)*1.9,
                phase*max(0.,endT-1.7*lost));
}

vec4 shade(vec2 uv, int view) {
    vec2 q = 2.0*uv-1.0;
    vec4 t = tanEye[view];
    // Center on this eye's forward ray before rotating into tracking space.
    // The plateau is 1:1. A quadratic shoulder reaches the unit boundary.
    if (opts.x<1.) {
        vec2 c = -(t.xz+t.yw)/(t.yw-t.xz);
        vec2 d = q-c;
        vec2 side = 1.-sign(d)*c;
        vec2 x = max(abs(d)-opts.z*side,vec2(0.))/(1.-opts.z);
        q = c+opts.xy*d+sign(d)*(1.-opts.xy)*x*x/side;
    }
    vec2 slope = mix(t.xz,t.yw,q*.5+.5);
    vec3 ro = eye[view].xyz;
    vec3 rd = normalize(rotate(rot[view],vec3(slope,-1)));
    vec3 c0 = vec3(-.64,-.43+.18*anim.w,-2.55);
    vec3 c1 = vec3(.64,-.64-.14*anim.w,-2.15);
    vec3 c2 = vec3(1.79,-.23+.25*anim.y,-3.26);
    vec3 c3 = vec3(-1.96,-.59-.12*anim.y,-3.42);
    mat2 a = spin(anim.xy), b = spin(anim.zw);
    float tf = (ground-ro.y)/rd.y;
    float id = 0.;
    vec4 hit = vec4(0.,1.,0., tf>0. ? min(tf,30.) : 30.);
    if (overlaps(ro,rd,c0,.71)) cube(ro,rd,c0,a,.405,hit,id);
    if (overlaps(ro,rd,c1,.89)) prismHit(ro,rd,c1,b,.278,hit,id);
    if (overlaps(ro,rd,c2,.44)) cube(ro,rd,c2,b,.25,hit,id);
    if (overlaps(ro,rd,c3,.71)) prismHit(ro,rd,c3,a,.22,hit,id);

    vec3 o0=vec3(.47*anim.x,.64+.19*anim.y,-2.95+.30*anim.y);
    vec3 o1=vec3(-1.31+.21*anim.z,.35+.23*anim.w,-2.76);
    vec3 o2=vec3(1.37-.19*anim.x,.83+.15*anim.y,-3.18);
    orb(ro,rd,o0,.145,hit,id);
    orb(ro,rd,o1,.101,hit,id);
    orb(ro,rd,o2,.173,hit,id);
    vec3 n = hit.xyz, p = ro+rd*hit.w;
    vec3 r = reflect(rd,n);
    float rim = pow(max(0.,1.+dot(rd,n)),4.);
    vec3 env = room((id==0. && hit.w>10.) ? rd : r);

    // Reuse the lighting evaluation for the reflected receiver. A ray
    // that misses the sculpture continues into the pavilion.
    vec3 surface = p;
    vec3 normal = n;
    float material = id;
    if (id==1.) {
        float floorT = r.y<-.01 ? (ground-p.y)/r.y : 40.;
        vec4 other = vec4(0.,1.,0.,min(floorT,24.));
        float mat = 0.;
        if (overlaps(p,r,c1,.89)) prismHit(p,r,c1,b,.278,other,mat);
        if (overlaps(p,r,c3,.71)) prismHit(p,r,c3,a,.22,other,mat);
        surface = p+r*other.w;
        normal = other.xyz;
        material = mat;
    }
    // Evaluate derivatives after ray paths reconverge and before material
    // branches, for both a directly visible floor and its mirror image.
    vec2 span = max(vec2(.0001),1.45*fwidth(surface.xz));
    float endT = min(hit.w,5.5);
    vec3 key = beam(sun,ro,rd,r,endT,surface,normal,material,c0,c1,c2,c3,o0,o1,o2,a,b);
    vec3 fill = beam(blue,ro,rd,r,endT,surface,normal,material,c0,c1,c2,c3,o0,o1,o2,a,b);
    vec3 radiance = vec3(.10,.128,.175)+amber*key.x+ice*fill.x;
    vec3 specular = amber*key.y+ice*fill.y;
    vec3 scatter = amber*key.z+ice*fill.z;
    vec3 col;
    if (id==0. && hit.w>=24.) {
        col=env;
    } else if (id==0.) {
        float fade=1.-smoothstep(7.,24.,hit.w);
        float occlusion=1.-.17/(.24+dot(p-c0,p-c0))-.155/(.23+dot(p-c1,p-c1));
        col=tile(p,fade,span)*radiance*max(.26,occlusion);
        col=mix(env,col+.29*rim*env,fade);
    } else if (id==1.) {
        vec3 refl=env;
        if (r.y<-.01) refl=mix(env,tile(surface,1.,span)*radiance,smoothstep(.05,.22,-r.y));
        if (material==2.) refl=jade*radiance;
        float bevel=max(0.,1.-abs(n.y));
        col=mix(vec3(1.,.62,.28),vec3(1.,.95,.84),.29+rim*.61)
            *(.034+refl*1.5+.065*bevel);
        col+=.18*gold*max(0.,p.y+.62);
    } else if (id==2.) {
        vec3 center=p.x>0.?c1:c3;
        float size=p.x>0.?.278:.22;
        float h=(p.y-center.y)/size;
        float ridge=min(abs(h+.64),abs(h+.46)*2.);
        vec3 glaze=mix(vec3(.008,.041,.09),vec3(.08,1.42,1.14),smoothstep(-1.,2.85,h));
        col=glaze*(radiance+.20)+.105*env+vec3(.39*rim);
        col+=gold*1.3*(1.-smoothstep(.02,.07,ridge));
    } else {
        col=vec3(.08,.21,.33)*radiance+env*.44+gold*rim;
        col+=gold*1.85*(1.-smoothstep(.02,.115,abs(n.y)));
    }
    col=(col+specular)*exp(-.038*endT)+.020*scatter;
    return vec4(sqrt(col/(1.+col)),min(1.,hit.w*.1));
}
