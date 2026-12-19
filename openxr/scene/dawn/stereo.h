#pragma once
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <string>
#include <EGL/eglext.h>
#include <vector>
#include "start.h"

// Private Dawn GL proc adapter, exclusively for the Prism GLES device.
// WebGPU does not expose multiview. Translate exactly the shared stereo vertex input
// and the draw attachments of Prism's two-layer scene and GI textures.
// Never install globally. A missing translation is a hard failure.
namespace prism::stereo {
struct Multiview {
    PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC attach{};
    GLuint texture[2]{};
    bool compiling=false, translated=false, drawing=false;
    unsigned attached=0;
};
static Multiview mv;
static void GL_APIENTRY storage(GLenum target,GLsizei levels,GLenum format,GLsizei w,GLsizei h,GLsizei layers) {
    glTexStorage3D(target,levels,format,w,h,layers);
    if(target==GL_TEXTURE_2D_ARRAY && layers==2 && w==inner && h==innerHeight && format==GL_RGBA8 && levels==1) {
        GLint texture=0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&texture);
        if (!mv.texture[0]) mv.texture[0]=GLuint(texture);
        else if (!mv.texture[1]) mv.texture[1]=GLuint(texture);
        DAWNLOG("multiview storage=%u inner=%d",unsigned(texture),inner);
    }
}
static void GL_APIENTRY framebuffer(GLenum target,GLenum attachment,GLuint texture,GLint mip,GLint layer){
    unsigned bit = texture==mv.texture[0] ? 1 : texture==mv.texture[1] ? 2 : 0;
    if (mv.drawing && texture && bit && attachment==GL_COLOR_ATTACHMENT0 &&
        mip==0 && layer==0 && (target==GL_DRAW_FRAMEBUFFER || target==GL_FRAMEBUFFER)) {
        mv.attach(target,attachment,texture,0,0,2);
        if(!(mv.attached&bit)) {
            auto status=glCheckFramebufferStatus(target);
            GLint n=0;
            glGetFramebufferAttachmentParameteriv(target,attachment,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_NUM_VIEWS_OVR,&n);
            DAWNLOG("GL_OVR_multiview2 status=%#x numViews=%d",status,n);
            if(status==GL_FRAMEBUFFER_COMPLETE && n==2) mv.attached|=bit;
        }
        return;
    }
    glFramebufferTextureLayer(target,attachment,texture,mip,layer);
}
static void GL_APIENTRY source(GLuint shader,GLsizei n,const GLchar *const *strings,const GLint *lengths) {
    if (mv.compiling) {
        GLint type=0;
        glGetShaderiv(shader,GL_SHADER_TYPE,&type);
        if (type==GL_VERTEX_SHADER) {
            std::string text;
            for(int i=0;i<n;++i) {
                if(lengths && lengths[i]>=0) text.append(strings[i],lengths[i]);
                else text+=strings[i];
            }
            const std::string token="gl_InstanceID";
            size_t pos=text.find(token), line=text.find('\n');
            if (pos!=std::string::npos && line!=std::string::npos && text.starts_with("#version") &&
                text.find(token,pos+token.size())==std::string::npos) {
                text.replace(pos,token.size(),"(int(gl_ViewID_OVR))");
                text.insert(line+1,"#extension GL_OVR_multiview2 : require\nlayout(num_views=2) in;\n");
                const GLchar *modified=text.c_str();
                glShaderSource(shader,1,&modified,nullptr);
                mv.translated=true;
                return;
            }
            DAWNLOG("Unexpected scene vertex source: %.1500s",text.c_str());
        }
    }
    glShaderSource(shader,n,strings,lengths);
}
// VrApi shares the application's context with its non-notifying TimeWarp
// context. Keep robust buffer access, matching only the reset policy.
static bool usedRobustExt=false;
static EGLContext EGLAPIENTRY create(EGLDisplay d,EGLConfig cfg,EGLContext share,const EGLint *a){
    std::vector<EGLint> attrs;
    if (a) for(;*a!=EGL_NONE;a+=2) {
        if(*a==EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT ||
           *a==EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_KHR) {
            DAWNLOG("VrApi EGL reset notification using default, robust access retained");
            continue;
        }
        attrs.push_back(a[0]); attrs.push_back(a[1]);
    }
    attrs.push_back(EGL_NONE);
    EGLContext context=eglCreateContext(d,cfg,share,attrs.data());
    if(context!=EGL_NO_CONTEXT) return context;
    // The Android EGL 1.5 wrapper accepts the core name (0x31b2), but
    // the Sailfish Adreno 384 driver accepts only the EXT name (0x30bf).
    // Retry just this attribute and keep the requested value.
    size_t robust=attrs.size();
    for(size_t i=0;i+1<attrs.size();i+=2) {
        if(attrs[i]==EGL_CONTEXT_OPENGL_ROBUST_ACCESS_EXT) return context;
        if(attrs[i]==EGL_CONTEXT_OPENGL_ROBUST_ACCESS && attrs[i+1]==EGL_TRUE) robust=i;
    }
    if(robust==attrs.size() || eglGetError()!=EGL_BAD_ATTRIBUTE) return context;
    const char *ext=eglQueryString(d,EGL_EXTENSIONS);
    if(!ext || !strstr(ext,"EGL_EXT_create_context_robustness")) return context;
    attrs[robust]=EGL_CONTEXT_OPENGL_ROBUST_ACCESS_EXT;
    context=eglCreateContext(d,cfg,share,attrs.data());
    if(context!=EGL_NO_CONTEXT) usedRobustExt=true;
    return context;
}
static __eglMustCastToProperFunctionPointerType resolve(const char *name){
    using Proc=__eglMustCastToProperFunctionPointerType;
    if(!strcmp(name,"eglCreateContext")) return reinterpret_cast<Proc>(create);
    if(!strcmp(name,"glShaderSource")) return reinterpret_cast<Proc>(source);
    if(!strcmp(name,"glTexStorage3D")) return reinterpret_cast<Proc>(storage);
    if(!strcmp(name,"glFramebufferTextureLayer")) return reinterpret_cast<Proc>(framebuffer);
    return eglGetProcAddress(name);
}
}
