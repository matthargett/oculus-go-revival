// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <GLES3/gl31.h>
#include <stdlib.h>
#include "verify.h"

namespace prism::full {
inline bool extent(GLenum target,GLuint id,int layers) {
    if(!id) return false;
    glBindTexture(target,id);
    GLint w=0,h=0,n=1;
    glGetTexLevelParameteriv(target,0,GL_TEXTURE_WIDTH,&w);
    glGetTexLevelParameteriv(target,0,GL_TEXTURE_HEIGHT,&h);
    if(target==GL_TEXTURE_2D_ARRAY)
        glGetTexLevelParameteriv(target,0,GL_TEXTURE_DEPTH,&n);
    if(dimensions(w,h,n,layers)) return true;
    ERR("FULL_EYES texture %u has %dx%dx%d",id,w,h,n);
    return false;
}

inline bool readEyes(const char *backend,const GLuint source[2],GLuint left,GLuint right) {
    if(!left || left==right || source[0]==source[1]) return false;
    auto *data=static_cast<uint32_t*>(calloc(1,bytes));
    if(!data) return false;
    // Preserve Dawn's cached GL state while inspecting the app's textures.
    GLint read=0,tex=0,array=0,pack=0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&array);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    constexpr GLenum rules[]={GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_PIXELS,GL_PACK_SKIP_ROWS};
    GLint saved[4]{};
    for(int i=0;i<4;++i) {
        glGetIntegerv(rules[i],&saved[i]);
        glPixelStorei(rules[i],i?0:4);
    }
    GLuint fbo=0;
    glGenFramebuffers(1,&fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
    bool ok=fbo && extent(GL_TEXTURE_2D_ARRAY,source[0],2) &&
        extent(GL_TEXTURE_2D_ARRAY,source[1],2) &&
        extent(GL_TEXTURE_2D,left,1) && extent(GL_TEXTURE_2D,right,1);
    for(int i=0;ok && i<4;++i) {
        if(i<2) glFramebufferTextureLayer(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,source[1],0,i);
        else glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,i==2?left:right,0);
        ok=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(ok) glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,data+i*N);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
    glDeleteFramebuffers(1,&fbo);
    glBindTexture(GL_TEXTURE_2D,tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY,array);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
    for(int i=0;i<4;++i) glPixelStorei(rules[i],saved[i]);
    GLenum error=glGetError();
    if(error || !ok) ERR("FULL_EYES readback failed %#x",error);
    bool pass=ok && !error && compare(backend,data);
    free(data);
    return pass;
}
} // namespace prism::full
