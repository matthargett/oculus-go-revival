// SPDX-License-Identifier: Apache-2.0
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include <vulkan/vulkan.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <time.h>
#include <vector>

// Emit only static driver capabilities, test operations and their durations.
// Never serialize VkPhysicalDeviceIDProperties, UUIDs, logs or system properties.
class Json {
    std::string out, close;
    void quote(const char *s) {
        if (!s) { out += "null"; return; }
        out += '"';
        for (; *s; ++s) {
            if (*s == '"' || *s == '\\') out += '\\';
            out += *s >= ' ' && *s <= '~' ? *s : '?';
        }
        out += '"';
    }
    void next(const char *k) {
        if (!out.empty() && out.back() != '[' && out.back() != '{') out += ',';
        if (k) { quote(k); out += ':'; }
    }
public:
    void object(const char *k = nullptr) { next(k); out += '{'; close += '}'; }
    void array(const char *k) { next(k); out += '['; close += ']'; }
    void end() { out += close.back(); close.pop_back(); }
    void text(const char *k, const char *v) { next(k); quote(v); }
    void flag(const char *k, bool v) { next(k); out += v ? "true" : "false"; }
    template<typename T> void number(const char *k, T v) {
        next(k);
        if constexpr (std::is_floating_point_v<T>) {
            char b[64];
            snprintf(b, sizeof(b), "%.9g", double(v));
            out += std::isfinite(v) ? b : "null";
        } else {
            out += std::to_string(v);
        }
    }
    template<typename T> void number(T v) { number(nullptr, v); }
    void version(const char *k, uint32_t v) {
        char b[64];
        snprintf(b, sizeof(b), "%u.%u.%u", VK_API_VERSION_MAJOR(v),
                 VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v));
        text(k, b);
    }
    const char *finish() { return close.empty() ? out.c_str() : "{}"; }
};

#include "fields.h"

template<typename T, typename Fn>
static std::vector<T> list(Json &j, const char *where, Fn call) {
    uint32_t n = 0;
    VkResult rc = call(&n, nullptr);
    std::vector<T> a;
    if (rc == VK_SUCCESS && n) {
        a.resize(n);
        rc = call(&n, a.data());
        if (n > a.size()) rc = VK_INCOMPLETE;
        else a.resize(n);
    }
    if (rc != VK_SUCCESS) { j.number(where, rc); a.clear(); }
    return a;
}

using Extensions = std::vector<VkExtensionProperties>;
static bool has(const Extensions &ext, const char *name) {
    for (const auto &x : ext) if (!strcmp(x.extensionName, name)) return true;
    return false;
}
static void extensions(Json &j, const Extensions &ext) {
    j.object("extensions");
    for (const auto &x : ext) j.number(x.extensionName, x.specVersion);
    j.end();
}
static void extent(Json &j, const char *k, VkExtent2D e) {
    j.array(k); j.number(e.width); j.number(e.height); j.end();
}

static void surfaceInfo(Json &j, VkPhysicalDevice d, VkSurfaceKHR surface) {
    VkSurfaceCapabilitiesKHR c{};
    j.object("surface");
    VkResult rc = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d, surface, &c);
    j.number("result", rc);
    if (!rc) {
        j.number("minImageCount", c.minImageCount); j.number("maxImageCount", c.maxImageCount);
        j.number("maxImageArrayLayers", c.maxImageArrayLayers);
        extent(j, "currentExtent", c.currentExtent);
        extent(j, "minImageExtent", c.minImageExtent);
        extent(j, "maxImageExtent", c.maxImageExtent);
        j.number("supportedUsageFlags", c.supportedUsageFlags);
        j.number("currentTransform", c.currentTransform);
        j.number("supportedTransforms", c.supportedTransforms);
        j.number("supportedCompositeAlpha", c.supportedCompositeAlpha);
    }
    auto modes = list<VkPresentModeKHR>(j, "modesError", [&](uint32_t *n, VkPresentModeKHR *v){
        return vkGetPhysicalDeviceSurfacePresentModesKHR(d, surface, n, v);
    });
    j.array("presentModes");
    for (auto m : modes) j.number(m);
    j.end();
    auto fmts = list<VkSurfaceFormatKHR>(j, "formatsError", [&](uint32_t *n, VkSurfaceFormatKHR *v){
        return vkGetPhysicalDeviceSurfaceFormatsKHR(d, surface, n, v);
    });
    j.array("formats");
    for (auto f : fmts) {
        j.object(); j.number("format", f.format); j.number("colorSpace", f.colorSpace); j.end();
    }
    j.end(); j.end();
}

static void features11(Json &j, VkPhysicalDevice d) {
    // Vulkan 1.1 uses the individual structures. The aggregate struct requires Vulkan 1.2.
    VkPhysicalDevice16BitStorageFeatures storage{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
    VkPhysicalDeviceMultiviewFeatures mv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES, &storage};
    VkPhysicalDeviceVariablePointersFeatures var{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VARIABLE_POINTERS_FEATURES, &mv};
    VkPhysicalDeviceProtectedMemoryFeatures mem{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES, &var};
    VkPhysicalDeviceSamplerYcbcrConversionFeatures yuv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, &mem};
    VkPhysicalDeviceShaderDrawParametersFeatures draws{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES, &yuv};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &draws};
    vkGetPhysicalDeviceFeatures2(d, &f);
    j.object("features11");
    dump(j, storage); dump(j, mv); dump(j, var); dump(j, mem); dump(j, yuv); dump(j, draws);
    j.end();
    VkPhysicalDevicePointClippingProperties clip{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_POINT_CLIPPING_PROPERTIES};
    VkPhysicalDeviceMultiviewProperties views{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES, &clip};
    VkPhysicalDeviceMaintenance3Properties m3{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES, &views};
    VkPhysicalDeviceSubgroupProperties sub{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &m3};
    VkPhysicalDeviceProtectedMemoryProperties prot{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_PROPERTIES, &sub};
    VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &prot};
    vkGetPhysicalDeviceProperties2(d, &p);
    j.object("properties11");
    dump(j, clip); dump(j, views); dump(j, m3); dump(j, sub); dump(j, prot);
    j.end();
}

static void bufferTest(Json &j, VkPhysicalDevice d, uint32_t family, const Extensions &extensions) {
    if (family == UINT32_MAX || !has(extensions, VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME) ||
        !has(extensions, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME)) return;
    const char *enable[] = {VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
                            VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
    float priority = 1;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family; q.queueCount = 1; q.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pQueueCreateInfos = &q; info.queueCreateInfoCount = 1;
    info.ppEnabledExtensionNames = enable; info.enabledExtensionCount = 2;
    VkDevice device{};
    VkResult rc = vkCreateDevice(d, &info, nullptr, &device);
    j.object("rgbaHardwareBufferTest"); j.number("createDevice", rc);
    if (!rc) {
        auto get = reinterpret_cast<PFN_vkGetAndroidHardwareBufferPropertiesANDROID>(
            vkGetDeviceProcAddr(device, "vkGetAndroidHardwareBufferPropertiesANDROID"));
        j.flag("function", !!get);
        if (get) {
            AHardwareBuffer_Desc desc{};
            desc.width = 64; desc.height = 64; desc.layers = 1;
            desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
            desc.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
            AHardwareBuffer *buf = nullptr;
            int status = AHardwareBuffer_allocate(&desc, &buf);
            j.number("allocate", status);
            if (!status) {
                VkAndroidHardwareBufferFormatPropertiesANDROID fmt{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
                VkAndroidHardwareBufferPropertiesANDROID props{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, &fmt};
                rc = get(device, buf, &props);
                j.number("properties", rc);
                if (!rc) {
                    j.number("allocationSize", props.allocationSize);
                    j.number("memoryTypeBits", props.memoryTypeBits);
                    j.number("format", fmt.format);
                    j.number("formatFeatures", fmt.formatFeatures);
                }
                AHardwareBuffer_release(buf);
            }
        }
        vkDestroyDevice(device, nullptr);
    }
    j.end();
}

static void physical(Json &j, VkPhysicalDevice d, VkSurfaceKHR s, uint32_t api) {
    VkPhysicalDeviceFeatures f{};
    VkPhysicalDeviceProperties p{};
    vkGetPhysicalDeviceFeatures(d, &f);
    vkGetPhysicalDeviceProperties(d, &p);
    bool core11 = std::min(api, p.apiVersion) >= VK_API_VERSION_1_1;
    j.object();
    j.text("deviceName", p.deviceName);
    j.number("vendorID", p.vendorID); j.number("deviceID", p.deviceID);
    j.number("deviceType", p.deviceType); j.version("apiVersion", p.apiVersion);
    j.number("driverVersion", p.driverVersion);
    j.object("limits"); dump(j, p.limits); j.end();
    j.object("features"); dump(j, f); j.end();
    j.object("sparseProperties"); dump(j, p.sparseProperties); j.end();
    if (core11) features11(j, d);
    auto ext = list<VkExtensionProperties>(j, "extensionsError", [&](uint32_t *n, VkExtensionProperties *v){
        return vkEnumerateDeviceExtensionProperties(d, nullptr, n, v);
    });
    extensions(j, ext);
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(d, &mem);
    j.array("heaps");
    for (unsigned i = 0; i < mem.memoryHeapCount; ++i) {
        j.object(); j.number("size", mem.memoryHeaps[i].size); j.number("flags", mem.memoryHeaps[i].flags); j.end();
    }
    j.end(); j.array("memoryTypes");
    for (unsigned i = 0; i < mem.memoryTypeCount; ++i) {
        j.object(); j.number("heapIndex", mem.memoryTypes[i].heapIndex);
        j.number("propertyFlags", mem.memoryTypes[i].propertyFlags); j.end();
    }
    j.end();
    uint32_t count = 0, graphics = UINT32_MAX;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &count, nullptr);
    std::vector<VkQueueFamilyProperties> queues(count);
    if (count) vkGetPhysicalDeviceQueueFamilyProperties(d, &count, queues.data());
    j.array("queueFamilies");
    for (uint32_t i = 0; i < count; ++i) {
        auto q = queues[i];
        if ((q.queueFlags & VK_QUEUE_GRAPHICS_BIT) && graphics == UINT32_MAX) graphics = i;
        j.object(); j.number("queueFlags", q.queueFlags); j.number("queueCount", q.queueCount);
        j.number("timestampValidBits", q.timestampValidBits);
        auto t = q.minImageTransferGranularity;
        j.array("minImageTransferGranularity"); j.number(t.width); j.number(t.height); j.number(t.depth); j.end();
        if (s) {
            VkBool32 present = 0;
            VkResult rc = vkGetPhysicalDeviceSurfaceSupportKHR(d, i, s, &present);
            if (!rc) j.flag("present", present);
            else j.number("presentError", rc);
        }
        j.end();
    }
    j.end();
    j.object("formats");
    for (auto a : formats) {
        if (a.value > VK_FORMAT_ASTC_12x12_SRGB_BLOCK && !core11) continue;
        VkFormatProperties info{};
        vkGetPhysicalDeviceFormatProperties(d, a.value, &info);
        j.object(a.name); j.number("value", a.value);
        j.number("linear", info.linearTilingFeatures); j.number("optimal", info.optimalTilingFeatures);
        j.number("buffer", info.bufferFeatures); j.end();
    }
    j.end();
    if (s) surfaceInfo(j, d, s);
    if (core11) bufferTest(j, d, graphics, ext);
    j.end();
}

static void vulkan(Json &j, ANativeWindow *w) {
    uint32_t version = VK_API_VERSION_1_0;
    auto query = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (query) j.number("versionResult", query(&version));
    j.version("loaderVersion", version);
    auto ext = list<VkExtensionProperties>(j, "extensionsError", [](uint32_t *n, VkExtensionProperties *v){
        return vkEnumerateInstanceExtensionProperties(nullptr, n, v);
    });
    extensions(j, ext);
    const char *names[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Pacific capabilities";
    app.apiVersion = std::min(version, VK_API_VERSION_1_1);
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    if (has(ext, names[0]) && has(ext, names[1]) && w) {
        info.ppEnabledExtensionNames = names; info.enabledExtensionCount = 2;
    }
    VkInstance instance{};
    VkResult rc = vkCreateInstance(&info, nullptr, &instance);
    j.version("requestedVersion", app.apiVersion); j.number("createInstance", rc);
    if (rc) return;
    VkSurfaceKHR s{};
    if (info.enabledExtensionCount) {
        VkAndroidSurfaceCreateInfoKHR sc{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        sc.window = w;
        rc = vkCreateAndroidSurfaceKHR(instance, &sc, nullptr, &s);
        if (rc) s = VK_NULL_HANDLE;
        j.number("createSurface", rc);
    }
    auto devices = list<VkPhysicalDevice>(j, "enumerateError", [&](uint32_t *n, VkPhysicalDevice *v){
        return vkEnumeratePhysicalDevices(instance, n, v);
    });
    j.array("devices");
    for (auto d : devices) physical(j, d, s, app.apiVersion);
    j.end();
    if (s) vkDestroySurfaceKHR(instance, s, nullptr);
    vkDestroyInstance(instance, nullptr);
}

static bool advertised(const char *extensions, const char *word) {
    if (!extensions) return false;
    size_t n = strlen(word);
    for (const char *p = extensions; (p = strstr(p, word)); p += n) {
        if ((p == extensions || p[-1] == ' ') && (!p[n] || p[n] == ' ')) return true;
    }
    return false;
}

struct Egl {
    EGLDisplay d = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface s = EGL_NO_SURFACE;
    bool initialized = false;
    ~Egl() {
        if (initialized) {
            eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (s) eglDestroySurface(d, s);
            if (context) eglDestroyContext(d, context);
            eglTerminate(d);
        }
        eglReleaseThread();
    }
    bool check(Json &j, const char *key, bool ok) {
        EGLint err = eglGetError();
        j.object(key);
        j.flag("ok", ok); j.number("error", err);
        j.end();
        return ok && err == EGL_SUCCESS;
    }
    bool open(Json &j) {
        d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        initialized = d && eglInitialize(d, nullptr, nullptr);
        return check(j, "initialize", initialized);
    }
    bool bind(Json &j, EGLConfig c) {
        const EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context = eglCreateContext(d, c, EGL_NO_CONTEXT, attrs);
        if (!check(j, "createContext", context != EGL_NO_CONTEXT)) return false;
        return check(j, "makeCurrent", eglMakeCurrent(d, s, s, context));
    }
    EGLConfig config(Json &j, EGLint type) {
        const EGLint attrs[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, type,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE
        };
        EGLConfig c{};
        EGLint n = 0, id = 0;
        if (!check(j, "chooseRGB8ES3", eglChooseConfig(d, attrs, &c, 1, &n)) || !n) return nullptr;
        if (!check(j, "queryConfig", eglGetConfigAttrib(d, c, EGL_CONFIG_ID, &id))) return nullptr;
        j.number("config", id);
        return c;
    }
    // The surface attribute is the requested mode. Context reports the active draw buffer.
    bool mode(Json &j, const char *name, EGLint target) {
        EGLint requested = 0, active = 0;
        j.object(name);
        bool a = check(j, "surface", eglQuerySurface(d, s, EGL_RENDER_BUFFER, &requested));
        bool b = check(j, "context", eglQueryContext(d, context, EGL_RENDER_BUFFER, &active));
        j.number("requested", requested); j.number("active", active);
        j.end();
        return a && b && requested == target && active == target;
    }
};

static void configs(Json &j, Egl &e) {
    EGLint n = 0;
    if (!e.check(j, "count", eglGetConfigs(e.d, nullptr, 0, &n)) || n <= 0) return;
    std::vector<EGLConfig> list(n);
    if (!e.check(j, "enumerate", eglGetConfigs(e.d, list.data(), n, &n))) return;
    j.array("configs");
    for (int i = 0; i < n; ++i) {
        j.object();
        struct Attribute { EGLint key; const char *name; };
#define ATTR(a) {EGL_##a, #a}
        const Attribute attrs[] = {
            ATTR(CONFIG_ID), ATTR(SURFACE_TYPE), ATTR(RENDERABLE_TYPE), ATTR(CONFORMANT),
            ATTR(RED_SIZE), ATTR(GREEN_SIZE), ATTR(BLUE_SIZE), ATTR(ALPHA_SIZE), ATTR(BUFFER_SIZE),
            ATTR(DEPTH_SIZE), ATTR(STENCIL_SIZE), ATTR(SAMPLE_BUFFERS), ATTR(SAMPLES),
            ATTR(NATIVE_VISUAL_ID), ATTR(NATIVE_VISUAL_TYPE), ATTR(CONFIG_CAVEAT),
            ATTR(MIN_SWAP_INTERVAL), ATTR(MAX_SWAP_INTERVAL), ATTR(COLOR_BUFFER_TYPE),
            ATTR(MAX_PBUFFER_WIDTH), ATTR(MAX_PBUFFER_HEIGHT), ATTR(MAX_PBUFFER_PIXELS)
        };
#undef ATTR
        for (auto x : attrs) {
            EGLint v = 0;
            if (eglGetConfigAttrib(e.d, list[i], x.key, &v)) j.number(x.name, v);
            else { j.object(x.name); j.number("error", eglGetError()); j.end(); }
        }
        j.end();
    }
    j.end();
}

static void offscreen(Json &j) {
    Egl e;
    if (!e.open(j)) return;
    j.text("vendor", eglQueryString(e.d, EGL_VENDOR));
    j.text("version", eglQueryString(e.d, EGL_VERSION));
    j.text("clientAPIs", eglQueryString(e.d, EGL_CLIENT_APIS));
    j.text("extensions", eglQueryString(e.d, EGL_EXTENSIONS));
    configs(j, e);
    auto c = e.config(j, EGL_PBUFFER_BIT);
    if (!c) return;
    const EGLint attr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    e.s = eglCreatePbufferSurface(e.d, c, attr);
    if (!e.check(j, "pbuffer", e.s != EGL_NO_SURFACE) || !e.bind(j, c)) return;
    j.object("gles");
    j.text("vendor", reinterpret_cast<const char *>(glGetString(GL_VENDOR)));
    j.text("renderer", reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    j.text("version", reinterpret_cast<const char *>(glGetString(GL_VERSION)));
    j.text("shadingLanguage", reinterpret_cast<const char *>(glGetString(GL_SHADING_LANGUAGE_VERSION)));
    j.text("extensions", reinterpret_cast<const char *>(glGetString(GL_EXTENSIONS)));
    GLint size = 0;
    j.object("limits");
#define LIMIT(x) glGetIntegerv(GL_##x, &size); j.number(#x, size)
    LIMIT(MAX_TEXTURE_SIZE);
    LIMIT(MAX_ARRAY_TEXTURE_LAYERS);
    LIMIT(MAX_DRAW_BUFFERS);
    LIMIT(MAX_RENDERBUFFER_SIZE);
    LIMIT(MAX_SAMPLES);
    LIMIT(MAX_UNIFORM_BLOCK_SIZE);
    LIMIT(MAX_COLOR_ATTACHMENTS);
    LIMIT(MAX_TEXTURE_IMAGE_UNITS);
    LIMIT(MAX_COMBINED_TEXTURE_IMAGE_UNITS);
    LIMIT(MAX_VERTEX_ATTRIBS);
#undef LIMIT
    j.end();
    j.number("queryError", glGetError());
    // Red and blue end points survive either RGB or RGBA configs.
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    GLubyte pixel[4]{};
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    GLenum error = glGetError();
    j.number("readError", error);
    j.array("pixel");
    for (auto v : pixel) j.number(v);
    j.end();
    j.flag("clearReadback", !error && pixel[0] == 255 && !pixel[1] && pixel[2] == 255);
    j.end();
}

static int64_t nowNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000LL + t.tv_nsec;
}

static void flushes(Json &j) {
    // A small, dim patch on black. Avoid flashing the entire panel.
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 8, 8);
    __android_log_print(ANDROID_LOG_INFO, "GoCapabilities", "CAPFRONT start");
    int64_t start = nowNs();
    GLenum error = GL_NO_ERROR;
    j.array("flushCpuNs");
    for (int i = 0; i < 72; ++i) {
        glClearColor(0.0f, (i & 1) ? 0.07f : 0.04f, 0.03f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        int64_t before = nowNs();
        glFlush();
        j.number(nowNs() - before);
        error = glGetError();
        if (error) break;
        const int64_t target = start + (i + 1) * 1000000000LL / 60;
        timespec t{time_t(target / 1000000000LL), long(target % 1000000000LL)};
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, nullptr);
    }
    j.end();
    j.number("loopDurationNs", nowNs() - start); j.number("glError", error);
    __android_log_print(ANDROID_LOG_INFO, "GoCapabilities", "CAPFRONT end");
    glDisable(GL_SCISSOR_TEST);
}

static void front(Json &j, ANativeWindow *window) {
    Egl e;
    if (!e.open(j)) return;
    auto ext = eglQueryString(e.d, EGL_EXTENSIONS);
    bool mut = advertised(ext, "EGL_KHR_mutable_render_buffer");
    bool automatic = advertised(ext, "EGL_ANDROID_front_buffer_auto_refresh");
    j.flag("advertisedMutable", mut); j.flag("advertisedAutoRefresh", automatic);
    if (!window || !mut) return;
    auto c = e.config(j, EGL_WINDOW_BIT | EGL_MUTABLE_RENDER_BUFFER_BIT_KHR);
    if (!c) return;
    e.s = eglCreateWindowSurface(e.d, c, window, nullptr);
    if (!e.check(j, "createWindowSurface", e.s != EGL_NO_SURFACE) || !e.bind(j, c)) return;
    if (!e.mode(j, "initial", EGL_BACK_BUFFER)) return;
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!e.check(j, "warmup", eglSwapBuffers(e.d, e.s))) return;
    glClear(GL_COLOR_BUFFER_BIT);
    j.number("warmupError", glGetError());
    if (!e.check(j, "requestSingle", eglSurfaceAttrib(e.d, e.s, EGL_RENDER_BUFFER, EGL_SINGLE_BUFFER))) return;
    e.mode(j, "beforeSwap", EGL_SINGLE_BUFFER);
    bool swapped = e.check(j, "swapSingle", eglSwapBuffers(e.d, e.s));
    bool single = e.mode(j, "afterSwap", EGL_SINGLE_BUFFER);
    if (swapped && single && automatic) {
        bool enabled = e.check(j, "autoOn", eglSurfaceAttrib(e.d, e.s, EGL_FRONT_BUFFER_AUTO_REFRESH_ANDROID, EGL_TRUE));
        if (enabled) flushes(j);
        e.check(j, "autoOff", eglSurfaceAttrib(e.d, e.s, EGL_FRONT_BUFFER_AUTO_REFRESH_ANDROID, EGL_FALSE));
    }
    // Restore on every departure after reaching the mutable transition.
    glFinish();
    j.number("finishError", glGetError());
    e.check(j, "requestBack", eglSurfaceAttrib(e.d, e.s, EGL_RENDER_BUFFER, EGL_BACK_BUFFER));
    e.check(j, "swapBack", eglSwapBuffers(e.d, e.s));
    bool restored = e.mode(j, "restored", EGL_BACK_BUFFER);
    j.flag("backConfirmed", restored);
    if (restored) {
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        e.check(j, "redraw", eglSwapBuffers(e.d, e.s));
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_gorevival_xr14_cap_Probe_collect(JNIEnv *env, jclass, jobject surface, jint stage) {
    auto w = ANativeWindow_fromSurface(env, surface);
    Json j;
    j.object();
    j.flag("hasWindow", w != nullptr);
    switch (stage) {
        case 0: vulkan(j, w); break;
        case 1: offscreen(j); break;
        case 2: front(j, w); break;
    }
    j.end();
    if (w) ANativeWindow_release(w);
    return env->NewStringUTF(j.finish());
}
