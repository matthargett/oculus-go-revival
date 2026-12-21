#pragma once
#define VK_USE_PLATFORM_ANDROID_KHR
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include "hx_runtime.h"
#include <android/native_window_jni.h>
#include <android/log.h>
#include <GLES3/gl3.h>
#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"PacificXR",__VA_ARGS__)
#define ERR(...) __android_log_print(ANDROID_LOG_ERROR,"PacificXR",__VA_ARGS__)
namespace go_vk {
extern VkInstance instance;
extern VkPhysicalDevice physical;
extern PFN_vkGetInstanceProcAddr get;
inline uint32_t maxExtent() { return 2560; }
bool select(bool vulkan);
bool extensions(bool device,char (&names)[4096]);
}
bool pacificTransfer(HxSwapchainGfx*,uint32_t,bool);

struct HxSessionGfx {
    bool vulkan,failed;
    uint64_t frames;
    ANativeWindow *window;
    EGLDisplay display;
    EGLConfig config;
    EGLContext context;
    EGLSurface surface;
    GLuint program;
    int uv,turn,tex;
};
// Only the eye swapchains change. Keep the presentation frames and
// the Android WSI image pool independent of this setting.
#ifdef PACIFIC_DOUBLE_BUFFER
constexpr int EyeBuffers=2;
#else
constexpr int EyeBuffers=3;
#endif
struct HxSwapchainGfx {
    uint32_t imageCount,arraySize;
    bool cube;
    uint32_t layerCount() const { return cube ? 6u : arraySize; }
    GLuint slices[EyeBuffers][2];
    VkImageView second[EyeBuffers];
    int width,height;
    GLuint textures[EyeBuffers];
#if PACIFIC_GL_SRGB
    bool srgb;
#endif
#ifdef PACIFIC_WARP
    GLsync consumed[EyeBuffers];
#endif
    VkImage images[EyeBuffers];
    VkDeviceMemory memory[EyeBuffers];
    VkImageView views[EyeBuffers];
    VkFence owner[EyeBuffers];
#ifdef PACIFIC_WARP
    uint64_t serial[EyeBuffers];
#endif
};
#ifdef GFX_VK
#ifdef PACIFIC_WARP
namespace warp {
#if PACIFIC_WARP_SPLIT
XrResult yieldQueue(HxSessionGfx*);
#endif
void late(const HxComposeView*);
XrQuaternionf rotation(int);
float gain();
void stop();
}
#endif
namespace wsi {
#if PACIFIC_WARP_TICKETS
// Written and read by the warp worker only.
struct PresentTimes { int64_t submit,enter,returned; };
inline PresentTimes presentTimes{};
#endif
bool bind(const XrGraphicsBindingVulkanKHR &);
void detach();
void stop();
bool images(HxSwapchainGfx*,XrSwapchainUsageFlags);
void destroyImages(HxSwapchainGfx*);
bool acquire(HxSwapchainGfx*,uint32_t);
#ifdef PACIFIC_WARP
bool dequeue(ANativeWindow*);
#endif
bool compose(ANativeWindow*,const HxComposeView*);
}
#endif
