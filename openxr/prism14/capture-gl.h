// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "audit.h"
namespace audit {
inline bool dimensions(const HxComposeView *v,int w,int h) {
    if(!fits(w,h))return false;
    for(int e=0;e<2;++e) {
        auto &r=v[e].rect;
        if(v[e].swapchain->width!=W || v[e].swapchain->height!=H || r.offset.x || r.offset.y ||
            r.extent.width!=W || r.extent.height!=H)return false;
    }
    return true;
}
// Called before eglSwapBuffers. Do not change the read framebuffer or
// GL_PACK state cached by the app or Dawn.
inline void capture(const HxComposeView *v,int w,int h) {
    if(!dimensions(v,w,h)) {ERR("XR_RGB skipped, non-native extent %dx%d",w,h);return;}
    auto *data=static_cast<uint32_t*>(malloc(Bytes));
    if(!data){ERR("XR_RGB allocation failed");return;}
    GLint old=0,pbo=0,params[4]{};
    GLenum pack[]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&old);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    for(int i=0;i<4;++i) {
        glGetIntegerv(pack[i],&params[i]);
        glPixelStorei(pack[i],i?0:4);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
    glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,data+2*N);
    GLuint fb=0;
    glGenFramebuffers(1,&fb);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,fb);
    bool ok=fb!=0;
    for(int e=0;e<2 && ok;++e) {
        GLuint tex=v[e].swapchain->textures[v[e].imageIndex];
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
        ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(ok)glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,data+e*N);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,old);
    glDeleteFramebuffers(1,&fb);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
    for(int i=0;i<4;++i)glPixelStorei(pack[i],params[i]);
    GLenum error=glGetError();
    if(!ok || error)ERR("XR_RGB glReadPixels failed status=%d error=%#x",ok,error);
    else log(data,w,h,true,false);
    free(data);
}
} // namespace audit
