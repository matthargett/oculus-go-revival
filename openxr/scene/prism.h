#pragma once
#include <android/log.h>
#include <jni.h>
#include <stdint.h>
#ifdef PRISM_VK
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#else
#include <EGL/egl.h>
#define XR_USE_GRAPHICS_API_OPENGL_ES
#endif
#define XR_USE_PLATFORM_ANDROID
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "Prism", __VA_ARGS__)
#define ERR(...) __android_log_print(ANDROID_LOG_ERROR, "Prism", __VA_ARGS__)
#define XR(expr) do { const XrResult r_ = (expr); if (XR_FAILED(r_)) { \
    ERR("%s failed %d", #expr, r_); return false; } } while (0)

namespace prism {
extern int width, height;
constexpr int count = 3;
struct Frame {
    float eye[2][4], rot[2][4], tan[2][4], anim[4], opts[4];
};
static_assert(sizeof(Frame) == 128);
extern int inner, innerHeight;
bool init(XrInstance, XrSystemId);
const void *binding();
bool images(XrSwapchain eyes[2]);
bool draw(const Frame&, const uint32_t indices[2]);
void shutdownImages();
void shutdown();
} // namespace prism
