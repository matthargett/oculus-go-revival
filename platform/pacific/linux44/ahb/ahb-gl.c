// SPDX-License-Identifier: GPL-2.0-only
// ABI 34 system EGL -> GLES -> AHardwareBuffer -> CPU. No private dispatch.
#include <android/hardware_buffer.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { W = 1280, H = 1440 };
typedef struct {
    AHardwareBuffer *buffer;
    EGLImageKHR image;
    GLuint tex, fbo;
    uint32_t stride;
} Target;

static EGLDisplay display;
static EGLSurface surface;
static EGLContext context;
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC clientBuffer;
static PFNEGLCREATEIMAGEKHRPROC createImage;
static PFNEGLDESTROYIMAGEKHRPROC destroyImage;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bindImage;
static PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC attachViews;
static PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC bindArray;
static Target eyes[2], array;
static GLuint readFbo, program;
static int rowOrder;

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "AHB_GL FAIL line %d %s EGL=%#x GL=%#x\n", __LINE__, #x, eglGetError(), \
            context && eglGetCurrentContext() == context ? glGetError() : 0); return false; \
} } while (0)
#define GL_OK() do { GLenum err = glGetError(); if (err != GL_NO_ERROR) { \
    fprintf(stderr, "AHB_GL FAIL line %d GL=%#x\n", __LINE__, err); return false; \
} } while (0)

static bool ext(const char *list, const char *name) {
    size_t n = strlen(name);
    if (!list) return false;
    for (const char *p = list; (p = strstr(p, name)); p += n)
        if ((p == list || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return true;
    return false;
}

static bool start(void) {
    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    CHECK(display != EGL_NO_DISPLAY);
    EGLint major, minor;
    CHECK(eglInitialize(display, &major, &minor));
    printf("AHB_GL EGL %d.%d vendor=%s\n", major, minor, eglQueryString(display, EGL_VENDOR));
    const char *egl = eglQueryString(display, EGL_EXTENSIONS);
    printf("AHB_GL extensions client_buffer=%d native_image=%d image_base=%d\n",
           ext(egl, "EGL_ANDROID_get_native_client_buffer"), ext(egl, "EGL_ANDROID_image_native_buffer"),
           ext(egl, "EGL_KHR_image_base"));
    CHECK(eglBindAPI(EGL_OPENGL_ES_API));
    const EGLint cfg[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
                          EGL_ALPHA_SIZE, 8, EGL_SAMPLE_BUFFERS, 0, EGL_NONE};
    EGLConfig config;
    EGLint n;
    CHECK(eglChooseConfig(display, cfg, &config, 1, &n) && n == 1);
    const EGLint ctx[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx);
    CHECK(context != EGL_NO_CONTEXT);
    const EGLint pb[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    surface = eglCreatePbufferSurface(display, config, pb);
    CHECK(surface != EGL_NO_SURFACE);
    CHECK(eglMakeCurrent(display, surface, surface, context));
    printf("AHB_GL GPU=%s GL=%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    const char *gl = (const char *)glGetString(GL_EXTENSIONS);
    CHECK(ext(gl, "GL_OES_EGL_image"));
    clientBuffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    createImage = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    destroyImage = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    bindImage = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    CHECK(clientBuffer && createImage && destroyImage && bindImage);
    if (ext(gl, "GL_OVR_multiview2")) {
        GLint maxViews = 0;
        glGetIntegerv(GL_MAX_VIEWS_OVR, &maxViews);
        printf("AHB_GL GL_OVR_multiview2 maxViews=%d\n", maxViews);
        if (maxViews >= 2)
            attachViews = (PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC)eglGetProcAddress("glFramebufferTextureMultiviewOVR");
    }
    if (ext(gl, "GL_EXT_EGL_image_storage"))
        bindArray = (PFNGLEGLIMAGETARGETTEXSTORAGEEXTPROC)eglGetProcAddress("glEGLImageTargetTexStorageEXT");
    printf("AHB_GL multiview=%d array_image_storage=%d\n", !!attachViews, !!bindArray);
    glDisable(GL_DITHER);
    glViewport(0, 0, W, H);
    GL_OK();
    return true;
}

static bool import(Target *t, uint32_t layers) {
    AHardwareBuffer_Desc d = {.width=W, .height=H, .layers=layers,
        .format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage=AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE};
    if (layers == 1) d.usage |= AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
    int rc = AHardwareBuffer_allocate(&d, &t->buffer);
    printf("AHB_GL allocate %ux%ux%u usage=%llx rc=%d\n", d.width, d.height, d.layers,
           (unsigned long long)d.usage, rc);
    CHECK(!rc && t->buffer);
    AHardwareBuffer_Desc actual;
    AHardwareBuffer_describe(t->buffer, &actual);
    CHECK(actual.width == W && actual.height == H && actual.layers == layers &&
          actual.stride >= W && actual.format == d.format && (actual.usage & d.usage) == d.usage);
    t->stride = actual.stride;
    EGLClientBuffer client = clientBuffer(t->buffer);
    CHECK(client);
    const EGLint attrs[] = {EGL_NONE};
    t->image = createImage(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client, attrs);
    CHECK(t->image != EGL_NO_IMAGE_KHR);
    GLenum target = layers == 1 ? GL_TEXTURE_2D : GL_TEXTURE_2D_ARRAY;
    glGenTextures(1, &t->tex);
    glBindTexture(target, t->tex);
    if (layers == 1) bindImage(target, (GLeglImageOES)t->image);
    else bindArray(target, (GLeglImageOES)t->image, NULL);
    GL_OK();
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(target, 0);
    if (layers == 1) {
        glGenFramebuffers(1, &t->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, target, t->tex, 0);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    }
    GL_OK();
    return true;
}

static bool shaders(bool mv) {
    const char *plain =
        "#version 300 es\n"
        "uniform highp uint eye; flat out highp uint view;\n"
        "void main(){view=eye;";
    const char *stereo =
        "#version 300 es\n#extension GL_OVR_multiview2 : require\n"
        "layout(num_views=2) in; flat out highp uint view;\n"
        "void main(){view=uint(gl_ViewID_OVR);";
    const char *triangle =
        "gl_Position=vec4(gl_VertexID==1?3.0:-1.0,gl_VertexID==2?3.0:-1.0,0.0,1.0);}\n";
    const char *fragment =
        "#version 300 es\nprecision highp float; precision highp int;\n"
        "flat in uint view; uniform uint passID; out vec4 color;\n"
        "void main(){uvec2 p=uvec2(gl_FragCoord.xy);"
        "uint b=(p.x>>8u)|((p.y>>8u)<<3u)|(view<<6u)|(passID<<7u);"
        "color=vec4(uvec4(p.x&255u,p.y&255u,b,255u))/255.0;}\n";
    program = glCreateProgram();
    for (int i = 0; i < 2; ++i) {
        const char *src[] = {i ? fragment : mv ? stereo : plain, triangle};
        GLuint shader = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(shader, i ? 1 : 2, src, NULL);
        glCompileShader(shader);
        GLint ok;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024] = {0};
            glGetShaderInfoLog(shader, sizeof(log), NULL, log);
            fprintf(stderr, "shader %d: %s\n", i, log);
        }
        glAttachShader(program, shader);
        glDeleteShader(shader);
        CHECK(ok);
    }
    glLinkProgram(program);
    GLint ok;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "link: %s\n", log);
    }
    CHECK(ok);
    glUseProgram(program);
    GLint loc = glGetUniformLocation(program, "passID");
    CHECK(loc >= 0);
    glUniform1ui(loc, mv);
    GL_OK();
    return true;
}

static uint32_t expected(unsigned x, unsigned y, unsigned eye, bool mv) {
    uint32_t b = (x >> 8) | ((y >> 8) << 3) | (eye << 6) | ((unsigned)mv << 7);
    return 0xff000000u | (b << 16) | ((y & 255) << 8) | (x & 255);
}

static bool verify(unsigned eye, bool mv) {
    const Target *t = &eyes[eye];
    void *data = NULL;
    int rc = AHardwareBuffer_lock(t->buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &data);
    if (rc) fprintf(stderr, "lock rc=%d\n", rc);
    CHECK(!rc && data);
    const uint32_t *p = data;
    uint32_t hash = 2166136261u;
    unsigned direct = 0, flipped = 0;
    for (unsigned y = 0; y < H; ++y) for (unsigned x = 0; x < W; ++x) {
        uint32_t pixel = p[(size_t)y*t->stride + x];
        direct += pixel != expected(x, y, eye, mv);
        flipped += pixel != expected(x, H-1-y, eye, mv);
        hash = (hash ^ pixel) * 16777619u;
    }
    printf("AHB_GL mode=%s eye=%u stride=%u hash=%08x first=%08x bad=%u bad_flip=%u\n",
           mv ? "multiview" : "direct", eye, t->stride, hash, p[0], direct, flipped);
    CHECK(!AHardwareBuffer_unlock(t->buffer, NULL));
    CHECK(!direct || !flipped);
    int order = direct ? -1 : 1;
    CHECK(!rowOrder || rowOrder == order);
    rowOrder = order;
    return true;
}

static bool draw(bool mv, bool imported) {
    CHECK(shaders(mv));
    if (mv) {
        if (imported) {
            CHECK(import(&array, 2));
        } else {
            glGenTextures(1, &array.tex);
            glBindTexture(GL_TEXTURE_2D_ARRAY, array.tex);
            glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, W, H, 2);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        }
        glGenFramebuffers(1, &array.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, array.fbo);
        attachViews(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, array.tex, 0, 0, 2);
        CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
        GLint views = 0;
        glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_NUM_VIEWS_OVR, &views);
        CHECK(views == 2);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        GL_OK();
        glGenFramebuffers(1, &readFbo);
    }
    for (int i = 0; i < 2; ++i) {
        glBindFramebuffer(GL_FRAMEBUFFER, eyes[i].fbo);
        if (mv) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, array.tex, 0, i);
            CHECK(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
            glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        } else {
            GLint loc = glGetUniformLocation(program, "eye");
            CHECK(loc >= 0);
            glUniform1ui(loc, i);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        GL_OK();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    glDeleteProgram(program);
    program = 0;
    // A synchronous correctness check. Both buffers are idle before the CPU lock.
    glFinish();
    GL_OK();
    CHECK(verify(0, mv) && verify(1, mv));
    printf("AHB_GL PASS %s rows=%s verified=%d\n", !mv ? "direct" :
           imported ? "AHB-array" : "GL-array", rowOrder > 0 ? "GL" : "reversed", 2*W*H);
    return true;
}

static void release(Target *t) {
    if (t->fbo) glDeleteFramebuffers(1, &t->fbo);
    if (t->tex) glDeleteTextures(1, &t->tex);
    if (t->image) destroyImage(display, t->image);
    if (t->buffer) AHardwareBuffer_release(t->buffer);
}

int main(int argc, char **argv) {
    setbuf(stdout, NULL);
    bool imported = argc == 2 && !strcmp(argv[1], "--ahb-array");
    if (getuid() != 2000 || geteuid() != 2000 || (argc != 1 && !imported)) return 2;
    puts("AHB_GL begin");
    bool ok = start() && import(&eyes[0], 1) && import(&eyes[1], 1) && draw(false, false);
    int rc = ok ? 0 : 1;
    if (ok && (!attachViews || (imported && !bindArray))) {
        puts("AHB_GL SKIP multiview missing required extensions");
        if (imported) rc = 77;
    } else if (ok && !draw(true, imported)) {
        rc = 1;
    }
    if (readFbo) glDeleteFramebuffers(1, &readFbo);
    if (program) glDeleteProgram(program);
    release(&array);
    release(&eyes[1]);
    release(&eyes[0]);
    if (display) {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface) eglDestroySurface(display, surface);
        if (context) eglDestroyContext(display, context);
        eglTerminate(display);
    }
    return rc;
}
