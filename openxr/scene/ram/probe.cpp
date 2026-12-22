// SPDX-License-Identifier: GPL-2.0-only
// Reuse the app's backend, including its private FBOs. Linker GC removes the
// OpenXR entry points. Only the two final target textures belong to the probe.
#include "gles.cpp"
#include "quality.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

extern "C" int __wrap___android_log_print(int,const char*,const char* fmt,...) {
    va_list va;
    va_start(va,fmt);
    int n=vfprintf(stderr,fmt,va);
    va_end(va);
    fputc('\n',stderr);
    return n;
}

namespace prism {
int width,height,inner,innerHeight;

#define CHECK_GLES(x) do {if(!(x)) { \
    fprintf(stderr,"gles FAIL line %d: %s gl=%#x egl=%#x\n",__LINE__,#x,glGetError(),eglGetError()); \
    return false; }} while(false)

static bool test(GLuint target[2],uint32_t* data) {
    Quality q;
    CHECK_GLES(quality(q,"","","",""));
    width=q.width; height=q.height;
    inner=q.inner; innerHeight=q.innerHeight;
    CHECK_GLES(initContext());
    printf("gles version %s\n",glGetString(GL_VERSION));
    CHECK_GLES(initScene());
    glGenTextures(2,target);
    for(int eye=0;eye<2;++eye) {
        glBindTexture(GL_TEXTURE_2D,target[eye]);
        glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,width,height);
        glGenFramebuffers(1,gl.output[eye]);
        glBindFramebuffer(GL_FRAMEBUFFER,gl.output[eye][0]);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target[eye],0);
        CHECK_GLES(complete());
    }
    glBindTexture(GL_TEXTURE_2D,0);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    CHECK_GLES(glGetError()==GL_NO_ERROR);
    printf("gles multiview %dx%dx2 -> %dx%d per eye\n",inner,innerHeight,width,height);
    const uint32_t indices[2]={};
    const unsigned pixels=width*height;
    uint32_t first[2]={};
    for(int frame=0;frame<3;++frame) {
        float t=frame==1 ? 1.f : 0.f;
        Frame f={{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
            {{-1,1,-1,1},{-1,1,-1,1}}, {cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
            {float(inner)/width,float(innerHeight)/height,q.center,0}};
        CHECK_GLES(draw(f,indices));
        uint32_t hash[2]={2166136261u,2166136261u};
        unsigned changed=0, opaque[2]={},lit[2]={};
        for(unsigned eye=0;eye<2;++eye) {
            glBindFramebuffer(GL_FRAMEBUFFER,gl.output[eye][0]);
            glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,data+pixels*eye);
            CHECK_GLES(glGetError()==GL_NO_ERROR);
            for(unsigned p=0;p<pixels;++p) {
                uint32_t v=data[p+pixels*eye];
                hash[eye]=(hash[eye]^v)*16777619u;
                opaque[eye]+=(v>>24)==255;
                lit[eye]+=(v&0xffffff)!=0;
                if(eye) changed+=data[p]!=v;
            }
        }
        printf("gles frame=%d hashes=%08x/%08x eye_diff=%u opaque=%u/%u lit=%u/%u\n",
               frame,hash[0],hash[1],changed,opaque[0],opaque[1],lit[0],lit[1]);
        CHECK_GLES(changed>pixels/1000 && hash[0]!=hash[1]);
        for(unsigned eye=0;eye<2;++eye) {
            CHECK_GLES(opaque[eye]==pixels && lit[eye]>pixels/2);
            if(!frame) first[eye]=hash[eye];
            else CHECK_GLES((hash[eye]==first[eye])==(frame==2));
        }
    }
    return true;
}
} // namespace prism

int main() {
    setbuf(stdout,nullptr); setbuf(stderr,nullptr);
    puts("gles begin Prism");
    GLuint targets[2]={};
    prism::Quality q;
    if(!prism::quality(q,"","","","")) return 1;
    auto data=static_cast<uint32_t*>(calloc(2*q.width*q.height,sizeof(uint32_t)));
    bool ok=data && prism::test(targets,data);
    free(data);
    if(eglGetCurrentContext()!=EGL_NO_CONTEXT) {
        prism::shutdownImages();
        glDeleteTextures(2,targets);
        ok=ok && glGetError()==GL_NO_ERROR;
    }
    prism::shutdown();
    printf("gles end %s\n",ok?"PASS":"FAIL");
    return ok?0:1;
}
