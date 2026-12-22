#include "prism.h"
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <string.h>
#include "build/shaders.h"

namespace prism {
namespace {
struct {
    XrGraphicsBindingOpenGLESAndroidKHR egl;
    EGLSurface surface;
    GLuint scene,bounce,resolve,intermediate[2],stereo[2],output[2][count];
} gl;

GLuint shader(GLenum type,const char *text) {
    GLuint s=glCreateShader(type);
    glShaderSource(s,1,&text,nullptr);
    glCompileShader(s);
    GLint ok=0;
    glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char msg[2048]{};
        glGetShaderInfoLog(s,sizeof(msg),nullptr,msg);
        ERR("compile %s",msg);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint program(const char *vert,const char *frag) {
    GLuint p=glCreateProgram();
    GLuint v=shader(GL_VERTEX_SHADER,vert),f=shader(GL_FRAGMENT_SHADER,frag);
    if (v) glAttachShader(p,v);
    if (f) glAttachShader(p,f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok=0;
    glGetProgramiv(p,GL_LINK_STATUS,&ok);
    if (!ok) {
        char msg[2048]{};
        glGetProgramInfoLog(p,sizeof(msg),nullptr,msg);
        ERR("link %s",msg);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}
bool complete() {
    auto status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status==GL_FRAMEBUFFER_COMPLETE) return true;
    ERR("framebuffer %#x",status);
    return false;
}
} // namespace

const void *binding() { return &gl.egl; }

static bool initContext() {
    auto &e=gl.egl;
    e.type=XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR;
    e.display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    const EGLint cfg[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT|EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE,0x40,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,
        EGL_ALPHA_SIZE,8,EGL_SAMPLES,0,EGL_NONE};
    const EGLint ctx[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    const EGLint pb[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
    EGLint n;
    if (!eglInitialize(e.display,nullptr,nullptr) || !eglChooseConfig(e.display,cfg,&e.config,1,&n) || !n)
        return false;
    e.context=eglCreateContext(e.display,e.config,nullptr,ctx);
    gl.surface=eglCreatePbufferSurface(e.display,e.config,pb);
    if (!eglMakeCurrent(e.display,gl.surface,gl.surface,e.context)) return false;
    if (!strstr(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),"GL_OVR_multiview2")) {
        ERR("GL_OVR_multiview2 absent");
        return false;
    }
    LOG("GLES %s native GL_OVR_multiview2",glGetString(GL_RENDERER));
    return true;
}

bool init(XrInstance xr, XrSystemId id) {
    PFN_xrGetOpenGLESGraphicsRequirementsKHR requirements;
    XR(xrGetInstanceProcAddr(xr,"xrGetOpenGLESGraphicsRequirementsKHR",
        reinterpret_cast<PFN_xrVoidFunction*>(&requirements)));
    XrGraphicsRequirementsOpenGLESKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR(requirements(xr,id,&limits));
    return initContext();
}

static bool initScene() {
    auto multiview=(PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    if (!multiview) return false;
    gl.scene=program(gl_scene_vert,gl_scene_frag);
    gl.resolve=program(gl_resolve_vert,gl_resolve_frag);
    if (!gl.scene || !gl.resolve) return false;
    gl.bounce=program(gl_bounce_vert,gl_bounce_frag);
    if (!gl.bounce) return false;
    for(int i=0;i<2;++i) {
        glGenTextures(1,&gl.intermediate[i]);
        glBindTexture(GL_TEXTURE_2D_ARRAY,gl.intermediate[i]);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,GL_RGBA8,inner,innerHeight,2);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D_ARRAY,0);
        glGenFramebuffers(1,&gl.stereo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER,gl.stereo[i]);
        multiview(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,gl.intermediate[i],0,0,2);
        if (!complete()) return false;
    }
    return true;
}

bool images(XrSwapchain eyes[2]) {
    if (!initScene()) return false;
    for (int i=0;i<2;++i) {
        XrSwapchainImageOpenGLESKHR set[count]{};
        for (auto &im:set) im.type=XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR;
        uint32_t n;
        XR(xrEnumerateSwapchainImages(eyes[i],count,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(set)));
        if (n<2 || n>count) return false;
        glGenFramebuffers(n,gl.output[i]);
        for (uint32_t j=0;j<n;++j) {
            glBindFramebuffer(GL_FRAMEBUFFER,gl.output[i][j]);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,set[j].image,0);
            if (!complete()) return false;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    return glGetError()==GL_NO_ERROR;
}

bool draw(const Frame &f,const uint32_t indices[2]) {
    glBindFramebuffer(GL_FRAMEBUFFER,gl.stereo[0]);
    glViewport(0,0,inner,innerHeight);
    glUseProgram(gl.scene);
    glUniform4fv(glGetUniformLocation(gl.scene,"eye"),2,&f.eye[0][0]);
    glUniform4fv(glGetUniformLocation(gl.scene,"rot"),2,&f.rot[0][0]);
    glUniform4fv(glGetUniformLocation(gl.scene,"tanEye"),2,&f.tan[0][0]);
    glUniform4fv(glGetUniformLocation(gl.scene,"anim"),1,f.anim);
    glUniform4fv(glGetUniformLocation(gl.scene,"opts"),1,f.opts);
    glDrawArrays(GL_TRIANGLES,0,3);
    glBindFramebuffer(GL_FRAMEBUFFER,gl.stereo[1]);
    glBindTexture(GL_TEXTURE_2D_ARRAY,gl.intermediate[0]);
    glUseProgram(gl.bounce);
    glUniform4fv(glGetUniformLocation(gl.bounce,"tanEye"),2,&f.tan[0][0]);
    glUniform4fv(glGetUniformLocation(gl.bounce,"opts"),1,f.opts);
    glDrawArrays(GL_TRIANGLES,0,3);
    glUseProgram(gl.resolve);
    glViewport(0,0,width,height);
    glUniform4fv(glGetUniformLocation(gl.resolve,"tanEye"),2,&f.tan[0][0]);
    glBindTexture(GL_TEXTURE_2D_ARRAY,gl.intermediate[1]);
    for (int i=0;i<2;++i) {
        glBindFramebuffer(GL_FRAMEBUFFER,gl.output[i][indices[i]]);
        glUniform4f(glGetUniformLocation(gl.resolve,"opts"),f.opts[0],f.opts[1],f.opts[2],float(i));
        glDrawArrays(GL_TRIANGLES,0,3);
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY,0);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    GLenum error=glGetError();
    if (error) ERR("glDraw error %#x",error);
    return !error;
}

void shutdownImages() {
    if (!gl.egl.context) return;
    glFinish();
    glUseProgram(0);
    for (auto &row:gl.output) glDeleteFramebuffers(count,row);
    glDeleteFramebuffers(2,gl.stereo);
    glDeleteTextures(2,gl.intermediate);
    glDeleteProgram(gl.scene);
    glDeleteProgram(gl.resolve);
    glDeleteProgram(gl.bounce);
}

void shutdown() {
    auto &e=gl.egl;
    if (e.display) {
        eglMakeCurrent(e.display,nullptr,nullptr,nullptr);
        if (e.context) eglDestroyContext(e.display,e.context);
        if (gl.surface) eglDestroySurface(e.display,gl.surface);
        eglTerminate(e.display);
    }
    gl={};
}
} // namespace prism
