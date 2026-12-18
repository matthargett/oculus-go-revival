// SPDX-License-Identifier: GPL-2.0-only
// Use the app's shader translation and EGLImage imports. Linker GC removes
// OpenXR entry points. The probe supplies three GL_TEXTURE_2D targets per eye.
#include "renderer.cpp"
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

static bool test(GLuint target[2][count],uint32_t* data) {
    Quality q;
    CHECK_GLES(quality(q,"","","",""));
    width=q.width; height=q.height;
    inner=q.inner; innerHeight=q.innerHeight;
    CHECK_GLES(initContext());
    printf("gles version %s\n",glGetString(GL_VERSION));
    GLint tex=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
    for(int eye=0;eye<2;++eye) {
        glGenTextures(count,target[eye]);
        for(int j=0;j<count;++j) {
            glBindTexture(GL_TEXTURE_2D,target[eye][j]);
            glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,width,height);
        }
    }
    glBindTexture(GL_TEXTURE_2D,tex);
    CHECK_GLES(glGetError()==GL_NO_ERROR);
    CHECK_GLES(initScene(target));
    printf("Dawn GLES multiview %dx%dx2 -> %dx%d per eye\n",inner,innerHeight,width,height);
    GLuint read=0;
    glGenFramebuffers(1,&read);
    const unsigned pixels=width*height;
    uint32_t first[2]={};
    for(int frame=0;frame<3;++frame) {
        float t=frame==1 ? 1.f : 0.f;
        Frame f={{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
            {{-1,1,-1,1},{-1,1,-1,1}}, {cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
            {float(inner)/width,float(innerHeight)/height,q.center,0}};
        const uint32_t indices[2]={uint32_t(frame),uint32_t(frame)};
        CHECK_GLES(draw(f,indices));
        GLint saved=0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&saved);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        uint32_t hash[2]={2166136261u,2166136261u};
        unsigned changed=0, opaque[2]={},lit[2]={};
        for(unsigned eye=0;eye<2;++eye) {
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target[eye][frame],0);
            CHECK_GLES(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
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
        glBindFramebuffer(GL_READ_FRAMEBUFFER,saved);
        printf("Dawn GLES frame=%d hashes=%08x/%08x eye_diff=%u opaque=%u/%u lit=%u/%u\n",
               frame,hash[0],hash[1],changed,opaque[0],opaque[1],lit[0],lit[1]);
        CHECK_GLES(changed>pixels/1000 && hash[0]!=hash[1]);
        for(unsigned eye=0;eye<2;++eye) {
            CHECK_GLES(opaque[eye]==pixels && lit[eye]>pixels/2);
            if(!frame) first[eye]=hash[eye];
            else CHECK_GLES((hash[eye]==first[eye])==(frame==2));
        }
    }
    glDeleteFramebuffers(1,&read);
    return true;
}
} // namespace prism

int main() {
    setbuf(stdout,nullptr); setbuf(stderr,nullptr);
    puts("Dawn GLES begin Prism");
    GLuint targets[2][prism::count]={};
    prism::Quality q;
    if(!prism::quality(q,"","","","")) return 1;
    auto data=static_cast<uint32_t*>(calloc(2*q.width*q.height,sizeof(uint32_t)));
    bool ok=data && prism::test(targets,data);
    free(data);
    if(eglGetCurrentContext()!=EGL_NO_CONTEXT) {
        prism::shutdownImages();
        for(auto &t:targets) glDeleteTextures(prism::count,t);
        ok=ok && glGetError()==GL_NO_ERROR;
    }
    prism::shutdown();
    printf("Dawn GLES end %s\n",ok?"PASS":"FAIL");
    return ok?0:1;
}
