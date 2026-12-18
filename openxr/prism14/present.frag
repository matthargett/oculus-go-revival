#version 450
layout(location=0) in vec2 v;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform sampler2D eye;
layout(push_constant) uniform U {vec4 uv; int turn;} pc;
void main() {
    vec2 p=pc.turn!=0?vec2(v.y,1.-v.x):v;
    color=texture(eye,pc.uv.xy+p*pc.uv.zw);
}
