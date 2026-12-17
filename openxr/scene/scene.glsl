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

vec3 tile(vec3 p, float fade) {
    vec2 s = p.xz*1.45;
    float v = mod(floor(s.x)+floor(s.y),2.);
    vec2 g = abs(fract(s)-.5);
    float grout = 1.-smoothstep(.482,.50,max(g.x,g.y));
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

float contact(vec3 p, vec3 c, float radius) {
    vec3 v = c-p;
    vec3 s = v-sun*max(0.,dot(v,sun));
    return min(.80,radius*radius*.75/dot(v,v))
         + .42*(1.-smoothstep(radius*.8,radius*1.7,length(s)));
}
vec4 shade(vec2 uv, int view) {
    vec2 q = 2.0*uv-1.0;
    q *= opts.y+(1.-opts.y)*abs(q);
    vec4 t = tanEye[view];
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

    orb(ro,rd,vec3(.47*anim.x,.64+.19*anim.y,-2.95+.30*anim.y),.145,hit,id);
    orb(ro,rd,vec3(-1.31+.21*anim.z,.35+.23*anim.w,-2.76),.101,hit,id);
    orb(ro,rd,vec3(1.37-.19*anim.x,.83+.15*anim.y,-3.18),.173,hit,id);
    vec3 n = hit.xyz, p = ro + rd*hit.w;
    vec3 r = reflect(rd,n);
    float light = max(0.,dot(n,sun));
    float rim = pow(max(0.,1.+dot(rd,n)),4.);
    // Evaluate the pavilion lighting once, even on a GPU that flattens
    // material branches. On distant floor rays blend into the horizon.
    vec3 env = room((id==0. && hit.w>10.) ? rd : r);
    vec3 col;
    if (id==0. && hit.w>=24.) {
        col = env;
    } else if (id==0.) {
        float fade = 1.0-smoothstep(7.,24.,hit.w);
        float shade = contact(p,c0,.52)+contact(p,c1,.54)+contact(p,c2,.34)+contact(p,c3,.44);
        col = tile(p,fade)*max(.12,1.-shade);
        col += .15*jade/(.3+dot(p-c1,p-c1))+.11*gold/(.3+dot(p-c0,p-c0));
        col *= vec3(.51,.63,.84)+.76*gold/(1.+.23*dot(p.xz-c0.xz,p.xz-c0.xz));
        col = mix(env,col+.29*rim*env,fade);
    } else if (id==1.) {
        vec3 refl = env;
        if (r.y<-.01) refl = tile(p+r*((ground-p.y)/r.y), smoothstep(.05,.22,-r.y));
        vec4 other = vec4(0,0,0,40);
        float mat = 0.;
        if (overlaps(p,r,c1,.89)) prismHit(p,r,c1,b,.278,other,mat);
        if (mat>0.) refl = jade*(.26+.9*max(0.,dot(other.xyz,sun)));
        float bevel = max(0.,1.-abs(n.y));
        col = mix(vec3(1.,.47,.12),vec3(1.,.92,.72),.23+rim*.62)
            * (.032+refl*1.54+.13*light+.065*bevel);
        col += .27*gold*max(0.,p.y+.62);
    } else if (id==2.) {
        vec3 center=p.x>0.?c1:c3;
        float size=p.x>0.?.278:.22;
        float h=(p.y-center.y)/size;
        // A narrow gold inlay around sea-green porcelain. A pair of
        // local area lights produces a moving, glossy highlight.
        vec3 point = vec3(-.35,.15,-1.4)-p;
        float fill = max(0.,dot(n,normalize(point)))/(1.+dot(point,point));
        float ridge = min(abs(h+.64),abs(h+.46)*2.);
        vec3 glaze = mix(vec3(.005,.038,.08),vec3(.05,1.25,1.03),smoothstep(-1.,2.85,h));
        col = glaze*(.39+.89*light+fill*2.1);
        col += vec3(.085,.35,.53)*max(0.,n.x)*.7;
        col += .08*env+vec3(.39*rim);
        col += gold*1.3*(1.-smoothstep(.02,.07,ridge));
        col += vec3(1.,.92,.72)*.82*pow(max(0.,dot(r,normalize(point))),34.);
    } else {
        col = vec3(.08,.21,.33)*(.15+.68*light)+env*.44+gold*rim;
        col += gold*1.85*(1.-smoothstep(.02,.115,abs(n.y)));
    }
    col += vec3(1.,.86,.64)*1.8*pow(max(0.,dot(r,sun)),80.);
    return vec4(sqrt(col/(1.+col)),min(1.,hit.w*.1));
}
