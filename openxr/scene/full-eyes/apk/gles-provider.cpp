// SPDX-License-Identifier: GPL-2.0-only
// Offline ABI test. Use the APK's actual GL or Dawn renderer, plus its own
// loader for DT_NEEDED. Only two XR entry points are supplied here. No session.
#include "prism.h"
#include "preview.h"
#ifdef PRISM_MOTION
#include "motion.h"
#endif
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace {
using namespace prism;
using namespace prism::full;
static_assert(count == 3 && sizeof(Frame) == 128);
struct Eye {
    GLuint texture[count];
    bool enumerated;
} targets[2];
int context;
const auto instance = reinterpret_cast<XrInstance>(&context);
bool queried;

XrResult requirements(XrInstance x, XrSystemId system, XrGraphicsRequirementsOpenGLESKHR *r) {
    if (x != instance || system != 1 || !r || r->type != XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR)
        return XR_ERROR_VALIDATION_FAILURE;
    r->minApiVersionSupported = XR_MAKE_VERSION(3, 0, 0);
    r->maxApiVersionSupported = XR_MAKE_VERSION(3, 2, 0);
    queried = true;
    return XR_SUCCESS;
}
} // namespace

extern "C" XrResult xrGetInstanceProcAddr(XrInstance x, const char *name, PFN_xrVoidFunction *out) {
    if (x != instance || !name || !out) return XR_ERROR_VALIDATION_FAILURE;
    *out = nullptr;
    if (strcmp(name, "xrGetOpenGLESGraphicsRequirementsKHR")) return XR_ERROR_FUNCTION_UNSUPPORTED;
    PFN_xrGetOpenGLESGraphicsRequirementsKHR fn = requirements;
    *out = reinterpret_cast<PFN_xrVoidFunction>(fn);
    return XR_SUCCESS;
}

extern "C" XrResult xrEnumerateSwapchainImages(XrSwapchain chain, uint32_t capacity, uint32_t *n,
                                                XrSwapchainImageBaseHeader *dst) {
    auto eye = reinterpret_cast<Eye *>(chain);
    if (eye != targets && eye != targets + 1) return XR_ERROR_HANDLE_INVALID;
    if (!n || (capacity && !dst)) return XR_ERROR_VALIDATION_FAILURE;
    *n = count;
    if (!capacity) return XR_SUCCESS;
    if (capacity < *n) return XR_ERROR_SIZE_INSUFFICIENT;
    auto set = reinterpret_cast<XrSwapchainImageOpenGLESKHR *>(dst);
    for (uint32_t i = 0; i < *n; ++i) {
        if (set[i].type != XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR || !eye->texture[i])
            return XR_ERROR_VALIDATION_FAILURE;
        set[i].image = eye->texture[i];
    }
    eye->enumerated = true;
    return XR_SUCCESS;
}

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "APK GL failed line %d: %s\n", __LINE__, #expr); return false; \
} } while (0)

namespace {
bool render(uint32_t *pixels, bool dawn) {
    const auto *egl = static_cast<const XrGraphicsBindingOpenGLESAndroidKHR *>(binding());
    CHECK(egl && egl->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR);
    CHECK(egl->display && egl->display == eglGetCurrentDisplay());
    CHECK(egl->context && egl->context == eglGetCurrentContext());
    const auto *gpu = glGetString(GL_RENDERER);
    const auto *ver = glGetString(GL_VERSION);
    CHECK(gpu && ver);
    printf("APK GL %s %s\n", gpu, ver);
    GLint bound = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    for (auto &eye : targets) {
        glGenTextures(count, eye.texture);
        for (GLuint texture : eye.texture) {
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, W, H);
        }
    }
    glBindTexture(GL_TEXTURE_2D, bound);
    CHECK(glGetError() == GL_NO_ERROR);
    XrSwapchain eyes[2] = {reinterpret_cast<XrSwapchain>(targets), reinterpret_cast<XrSwapchain>(targets+1)};
    CHECK(images(eyes));
    CHECK(targets[0].enumerated && targets[1].enumerated);
    GLuint read = 0;
    glGenFramebuffers(1, &read);
    uint32_t first[2] = {};
    for (uint32_t k = 0; k < count; ++k) {
        float t = k == 1 ? 1.f : 0.f;
        Frame f = {{{-.03175f,0,0,0},{.03175f,0,0,0}},{{0,0,0,1},{0,0,0,1}},
                   {{-1,1,-1,1},{-1,1,-1,1}},{cosf(.66f*t),sinf(.66f*t),cosf(.95f*t),sinf(.95f*t)},
                   {1,1,1,0}};
        const uint32_t indices[2] = {k,k};
        CHECK(draw(f, indices));
        GLint saved = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, read);
        uint32_t hash[2] = {2166136261u,2166136261u};
        unsigned different = 0;
        for (int e = 0; e < 2; ++e) {
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   targets[e].texture[k], 0);
            CHECK(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels + N*e);
            CHECK(glGetError() == GL_NO_ERROR);
            for (int p = 0; p < N; ++p) {
                uint32_t px = pixels[N*e+p];
                CHECK((px >> 24) == 255 && (px & 0xffffff));
                hash[e] = (hash[e] ^ px) * 16777619u;
                if (e) different += pixels[p] != px;
            }
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, saved);
        printf("APK_%s frame=%u eyes=%dx%dx2 hash=%08x/%08x changed=%u\n",
               dawn ? "DAWN_GLES" : "GLES", k, W, H, hash[0], hash[1], different);
        CHECK(different > N/1000 && hash[0] != hash[1]);
#ifdef PRISM_MOTION
        CHECK(publishMotion(dawn ? "dawn-gles" : "gles", k, pixels, true));
#else
        if (!k) preview(dawn ? "apk-dawn-gles" : "apk-gles", pixels, true);
#endif
        for (int e = 0; e < 2; ++e) {
            if (!k) first[e] = hash[e];
            else CHECK((first[e] == hash[e]) == (k == 2));
        }
    }
    glDeleteFramebuffers(1, &read);
    return glGetError() == GL_NO_ERROR;
}
} // namespace

int main() {
    if (getuid() != 2000 || geteuid() != 2000) return 2;
    setbuf(stdout, nullptr);
    const bool dawn = dlsym(RTLD_DEFAULT, "_ZN9DawnState5startE15WGPUBackendTypePFPFvvEPKcE");
    printf("Prism APK %s backend test, offscreen\n", dawn ? "Dawn GLES" : "GLES");
    width = inner = W;
    height = innerHeight = H;
    auto *pixels = static_cast<uint32_t *>(calloc(2*N, sizeof(uint32_t)));
    if (!pixels) return 3;
    bool started = init(instance, 1);
    bool ok = started && queried && render(pixels, dawn);
    free(pixels);
    if (started && eglGetCurrentContext() != EGL_NO_CONTEXT) {
        shutdownImages();
        for (auto &eye : targets) glDeleteTextures(count, eye.texture);
        if (glGetError() != GL_NO_ERROR) ok = false;
    }
    shutdown();
    printf("APK_%s %s\n", dawn ? "DAWN_GLES" : "GLES", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
