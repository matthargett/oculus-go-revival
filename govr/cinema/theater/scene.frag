#version 450
layout(location=0) in vec2 uv;
layout(location=1) flat in int eye;
layout(location=0) out vec4 color;

layout(push_constant) uniform View {
    vec4 origin[2], right[2], up[2], center[2];
};

float line(float distance, float radius) {
    return 1.0 - smoothstep(radius * .5, radius, abs(distance));
}

// Intersect a theater drum and two horizontal planes, in metres. All light
// is static so quiet head poses can reuse the most recent projection.
void main() {
    vec2 q = 2.*uv - 1.;
    q *= .375 + .625*abs(q);
    vec3 ro = origin[eye].xyz;
    vec3 rd = normalize(center[eye].xyz + q.x*right[eye].xyz + q.y*up[eye].xyz);
    float a = max(dot(rd.xz, rd.xz), .00001);
    float b = dot(ro.xz, rd.xz);
    float side = (sqrt(max(0., b*b + a*(16. - dot(ro.xz, ro.xz)))) - b)/a;
    bool ceiling = rd.y > 0.;
    float cap = (ceiling ? 2.3-ro.y : 1.32+ro.y) / max(abs(rd.y), .00001);
    vec3 p = ro + rd*min(side,cap);
    vec3 amber = vec3(.64,.32,.125);
    vec3 cyan = vec3(.084,.24,.265);
    vec3 c;
    if (cap < side) {
        float r=length(p.xz);
        if (ceiling) {
            c = vec3(.023,.036,.067) + vec3(.02,.045,.065)*(1.-smoothstep(.3,2.3,r));
            c += cyan*(.42*line(r-1.8,.09) + .18*line(r-1.8,.44));
            c += amber*(.44*line(r-3.22,.055) + .13*line(r-3.22,.4));
            c += vec3(.028,.035,.04)*line(r-2.76,.12);
        } else {
            c = vec3(.049,.032,.051) + vec3(.040,.012,.007)*smoothstep(1.4,3.94,r);
            c += amber*(.38*line(r-2.76,.045) + .11*line(r-2.76,.24));
            c += cyan*(.24*line(r-1.4,.035) + .13*line(r-1.4,.22));
            c += amber*.22*smoothstep(3.34,4.,r);
        }
    } else {
        // Deep blue acoustic panels, copper ribs and recessed wall lights.
        float angle = atan(p.x,-p.z);
        float u = abs(fract(angle*1.9098593+.5)-.5)*2.;
        float arch = max(u, length(vec2(u,max(0.,p.y-.67)*1.16)));
        float height = smoothstep(-1.28,-.1,p.y)*(1.-smoothstep(1.,2.36,p.y));
        c = vec3(.044,.044,.074) + vec3(.017,.042,.063)*height;
        c += cyan*.27*(1.-smoothstep(.48,.84,arch))*height;
        c += amber*(.18*line(arch-.84,.046) + .055*line(arch-.84,.19))*height;
        float post = smoothstep(.875,.95,u);
        c = mix(c, vec3(.120,.064,.046), post);
        c += amber*line(u-1.,.071)*(.17 + .46*line(p.y-.68,.6));
        c += amber*(.52*line(p.y-1.91,.06)+.15*line(p.y-1.91,.32));
        c += amber*(.40*line(p.y+1.20,.061)+.11*line(p.y+1.2,.32));
        c += cyan*.48*line(p.y+.81,.038);
        // The wall directly behind the film stays dark for contrast.
        c *= .25 + .75*smoothstep(.76,1.22,abs(angle));
    }
    color = vec4(c,1.);
}
