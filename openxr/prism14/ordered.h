// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Included in warp. The packet and the source ownership table are
// protected by the same mutex as publication and swapchain acquisition.
#include "build/ordered-shaders.h"
static PacificLayers ordered;
template<class Visit> static bool forEachSource(Visit visit) {
    for(unsigned n=0;n<ordered.count;++n) {
        auto &layer=ordered.items[n];
        if(layer.quad) {
            if(!visit(layer.plane.swapchain,layer.plane.imageIndex))return false;
        } else for(auto &v:layer.views)if(!visit(v.swapchain,v.imageIndex))return false;
    }
    return true;
}

// An overlay may cross an eye edge or the near plane. Clip it as geometry,
// then interpolate the texture coordinates in perspective. World-space
// positions are transformed into the render pose of the eye on the CPU.
// A projection is sampled on rays rotated into the source view's basis.
struct OrderedGL {
    GLuint program,fb,vao;
    GLint rot,offset,size,crop,projection,tangent,alpha;
    HxSwapchainGfx image[2];
    HxComposeView views[2];
    uint64_t serial;

    bool start(bool srgb) {
        constexpr const char *stages[]={R"glsl(#version 300 es
precision highp float;
uniform vec4 rot;
uniform vec3 offset;
uniform vec2 size;
uniform highp int projection;
out vec3 ray;
vec3 rotate(vec3 v) {
    vec3 t=2.0*cross(rot.xyz,v);
    return v+rot.w*t+cross(rot.xyz,t);
}
void main() {
    vec2 uv=vec2(gl_VertexID&1,gl_VertexID>>1);
    if(projection!=0) {
        vec2 xy=uv*2.-1.;
        gl_Position=vec4(xy,0.,1.);
        ray=rotate(vec3(xy,-1.));
    } else {
        vec3 p=rotate(vec3((uv-0.5)*size,0.))+offset;
        gl_Position=vec4(p.xy,0.0001,-p.z);
        ray=vec3(uv,0.);
    }
}
)glsl",R"glsl(#version 300 es
precision highp float;
in vec3 ray;
uniform highp int projection;
uniform vec4 tangent;
uniform vec4 crop;
uniform int alpha;
uniform highp sampler2D src;
uniform highp samplerCube sky;
uniform vec3 offset;
layout(location=0) out vec4 color;
vec2 curvedUV(bool cylinder, vec3 origin, vec3 ray, vec4 params);
void main() {
    vec2 uv=ray.xy;
    if(projection==4) {
        color=textureLod(sky,ray,0.);
    } else {
    if(projection>=2) {
        uv=curvedUV(projection==2,offset,ray,tangent);
        if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))discard;
    } else if(projection!=0) {
        if(ray.z>=-1e-6)discard;
        uv=(uv/-ray.z-tangent.xy)*tangent.zw;
        if(any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1))))discard;
    }
    vec2 halfTexel=0.5/vec2(textureSize(src,0));
    vec2 xy=crop.xy+clamp(uv*crop.zw,halfTexel,max(halfTexel,crop.zw-halfTexel));
    color=textureLod(src,xy,0.);
    }
    if(alpha==0)color.a=1.;
    else if(alpha==2)color.rgb*=color.a;
}
)glsl"};
        program=glCreateProgram();
        for(int i=0;i<2;++i) {
            GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
            const char *src=stages[i];
            const char *parts[]={src,curved_glsl};
            glShaderSource(sh,i?2:1,parts,nullptr);
            glCompileShader(sh);
            GLint ok=0;
            glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
            if(!ok) {
                char log[512]{};
                glGetShaderInfoLog(sh,sizeof(log),nullptr,log);
                ERR("ordered GLSL %s",log);glDeleteShader(sh);return false;
            }
            glAttachShader(program,sh);
            glDeleteShader(sh);
        }
        glLinkProgram(program);
        GLint linked=0;
        glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked) {
            char log[512]{};
            glGetProgramInfoLog(program,sizeof(log),nullptr,log);
            ERR("ordered link %s",log);return false;
        }
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program,"src"),0);
        glUniform1i(glGetUniformLocation(program,"sky"),1);
        rot=glGetUniformLocation(program,"rot");offset=glGetUniformLocation(program,"offset");
        size=glGetUniformLocation(program,"size");crop=glGetUniformLocation(program,"crop");
        projection=glGetUniformLocation(program,"projection");
        tangent=glGetUniformLocation(program,"tangent");alpha=glGetUniformLocation(program,"alpha");
        glGenFramebuffers(1,&fb);
        glGenVertexArrays(1,&vao);
        for(auto &im:image) {
            im.width=1280;im.height=1440;
#if PACIFIC_GL_SRGB
            im.srgb=srgb;
#endif
            glGenTextures(1,im.textures);
            glBindTexture(GL_TEXTURE_2D,im.textures[0]);
            glTexStorage2D(GL_TEXTURE_2D,1,srgb?GL_SRGB8_ALPHA8:GL_RGBA8,im.width,im.height);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        }
        LOG("XR_ORDERED GL ready srgb=%d",srgb);
        return fb && vao && rot>=0 && offset>=0 && size>=0 && crop>=0 &&
            projection>=0 && tangent>=0 && alpha>=0 && glGetError()==GL_NO_ERROR;
    }

    void drawLayer(const PacificLayer &layer,int eye) {
        auto target=latest[eye].pose;
        HxSwapchainGfx *sc;
        uint32_t index,slice;
        XrRect2Di rect;
        int blend;
        glUniform1i(projection,!layer.quad);
        if(layer.quad) {
            const auto &p=layer.plane;
            if(p.eye!=-1 && p.eye!=eye)return;
            bool curved=p.shape!=HX_SHAPE_QUAD;
            auto pose=curved?hx::compose(hx::inverse(p.pose),target):hx::compose(hx::inverse(target),p.pose);
            if(curved) {
                glUniform1i(projection,p.shape+1);
                glUniform4f(tangent,p.radius,p.centralAngle,
                    p.shape==HX_SHAPE_CYLINDER?p.aspectRatio:p.upperAngle,p.lowerAngle);
            }
            glUniform4fv(rot,1,&pose.orientation.x);
            glUniform3fv(offset,1,&pose.position.x);
            glUniform2f(size,p.size.width,p.size.height);
            sc=p.swapchain;index=p.imageIndex;slice=p.arraySlice;rect=p.rect;blend=p.blendAlpha;
        } else {
            auto &v=layer.views[eye];
            auto q=hx::qmul(hx::qconj(v.pose.orientation),target.orientation);
            glUniform4fv(rot,1,&q.x);
            float l=tanf(v.fov.angleLeft),r=tanf(v.fov.angleRight);
            float b=tanf(v.fov.angleDown),t=tanf(v.fov.angleUp);
            if(!(l!=r && t!=b))return;
            glUniform4f(tangent,l,b,1.f/(r-l),1.f/(t-b));
            sc=v.swapchain;index=v.imageIndex;slice=v.arraySlice;rect=v.rect;blend=v.blendAlpha;
        }
        glUniform1i(alpha,blend?(layer.straight?2:1):0);
        glUniform4f(crop,float(rect.offset.x)/sc->width,float(rect.offset.y)/sc->height,
                    float(rect.extent.width)/sc->width,float(rect.extent.height)/sc->height);
        if(sc->cube) {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_CUBE_MAP,sc->textures[index]);
            glActiveTexture(GL_TEXTURE0);
        } else glBindTexture(GL_TEXTURE_2D,sc->arraySize>1?sc->slices[index][slice]:sc->textures[index]);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }

    bool draw() {
        // The warp context owns the intermediate pair throughout its life.
        // Repeated display periods reproject the completed pair.
        if(source==serial)return true;
        bool srgb=false;
#if PACIFIC_GL_SRGB
        forEachSource([&](HxSwapchainGfx *sc,unsigned){srgb|=sc->srgb;return true;});
        if(program && image[0].srgb!=srgb)stop();
#endif
        if(!program && !start(srgb))return false;
        glBindVertexArray(vao);
        glUseProgram(program);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_CULL_FACE);
        glBindFramebuffer(GL_FRAMEBUFFER,fb);
        for(int eye=0;eye<2;++eye) {
            auto &im=image[eye];
            views[eye]=latest[eye];
            views[eye].swapchain=&im;
            views[eye].imageIndex=0;
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,im.textures[0],0);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)return false;
            glViewport(0,0,im.width,im.height);
            glClear(GL_COLOR_BUFFER_BIT);
            for(unsigned n=0;n<ordered.count;++n)drawLayer(ordered.items[n],eye);
        }
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        serial=source;
        return glGetError()==GL_NO_ERROR;
    }
    bool consumed() {
        return forEachSource([](HxSwapchainGfx *sc,unsigned i){
            auto &f=sc->consumed[i];
            if(f)glDeleteSync(f);
            f=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
            return f!=nullptr;
        });
    }
    void stop() {
        if(fb)glDeleteFramebuffers(1,&fb);
        if(vao)glDeleteVertexArrays(1,&vao);
        for(auto &im:image)glDeleteTextures(1,im.textures);
        if(program)glDeleteProgram(program);
        program=fb=vao=0;
    }
};
