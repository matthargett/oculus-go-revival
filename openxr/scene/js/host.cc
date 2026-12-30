// SPDX-License-Identifier: GPL-3.0-only
// Prism drawn from JavaScript: V8 and Dawn's WebGPU binding in this process, with no browser.
// This file takes the place of dawn-vk/renderer.cpp in the native Dawn client. OpenXR, the
// Vulkan device shared with the runtime and the eye-image bridge are that client's, unchanged.
// The frame is encoded by the script from bundle.mjs, which holds the browser page's own
// renderer() and WGSL. Built only inside a Dawn checkout; see BUILD.gn and README.md.
//
// NOT YET BUILT OR RUN. Written against Dawn 08ce7086 (src/dawn/node/standalone/main.cpp).
// It passes a syntax-only check with the NDK compiler against V8 16.2 and Dawn's headers.
#include "prism.h"
#include "vk-bridge.h"
#include "bundle.h"
#include "profile.h"

#include <libplatform/libplatform.h>
#include <v8.h>

#include "src/dawn/node/Module.h"
#include "src/dawn/node/napi_v8/napi_v8.h"
#include "src/dawn/node/standalone/EventLoop.h"
#include "src/dawn/node/standalone/Polyfills.h"

#include <memory>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef PRISM_V8_FLAGS
#define PRISM_V8_FLAGS ""
#endif

namespace prism {
bool inspectEyes;
namespace {
using dawn::node::standalone::EventLoop;

// V8 cannot be started twice in one process, so the engine lives until the process ends.
struct Engine {
    std::unique_ptr<v8::Platform> platform;
    std::unique_ptr<v8::ArrayBuffer::Allocator> allocator;
    v8::Isolate* isolate{};
    v8::Global<v8::Context> context;
    napi_env env{};
    EventLoop* loop{};
    v8::Global<v8::Object> state;      // globalThis.__prism
    v8::Global<v8::Function> frame;    // __prism.frame
    v8::Global<v8::Float32Array> data; // the 32 floats of Frame
    void* bytes{};                     // its storage, alive as long as data
    bool closed = false;
};
Engine* js;
unsigned frames;

double seconds() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

v8::Local<v8::String> text(v8::Isolate* isolate, const char* s) {
    return v8::String::NewFromUtf8(isolate, s).ToLocalChecked();
}

// Reads __prism.error. Returns true, and logs it, when the script has recorded one.
bool failed(Engine& e, v8::Local<v8::Context> context) {
    v8::Local<v8::Value> error;
    if (!e.state.Get(e.isolate)->Get(context, text(e.isolate, "error")).ToLocal(&error) || error->IsNullOrUndefined()) {
        return false;
    }
    v8::String::Utf8Value message(e.isolate, error);
    ERR("PJS script error: %s", *message ? *message : "?");
    return true;
}

void report(Engine& e, v8::TryCatch& caught, const char* where) {
    v8::String::Utf8Value message(e.isolate, caught.Exception());
    ERR("PJS %s threw: %s", where, *message ? *message : "?");
}

bool start() {
    if (js) {
        ERR("PJS cannot start V8 twice in one process");
        return false;
    }
    auto e = std::make_unique<Engine>();
    v8::V8::SetFlagsFromString(PRISM_V8_FLAGS);
    e->platform = v8::platform::NewDefaultPlatform();
    v8::V8::InitializePlatform(e->platform.get());
    v8::V8::Initialize();
    e->allocator.reset(v8::ArrayBuffer::Allocator::NewDefaultAllocator());
    v8::Isolate::CreateParams params;
    params.array_buffer_allocator = e->allocator.get();
    e->isolate = v8::Isolate::New(params);
    // Entered for the life of the process. Every call below is on this, the activity's, thread.
    e->isolate->Enter();
    v8::HandleScope scope(e->isolate);
    v8::Local<v8::Context> context = v8::Context::New(e->isolate);
    context->Enter();
    e->context.Reset(e->isolate, context);

    e->env = dawn::napi_v8::CreateEnv(e->isolate, context, e->platform.get());
    Napi::Env env(e->env);
    e->loop = &dawn::napi_v8::GetEventLoop(e->env);
    // Timers, console and the Event classes the binding subclasses. Must precede the binding.
    dawn::node::standalone::RegisterPolyfills(env, *e->loop);
    Napi::Object exports = Napi::Object::New(env);
    ::Initialize(env, exports);
    Napi::Object global = env.Global();
    global.Set("_webgpu_module", exports);
    Napi::Value types = exports.Get("globals");
    if (types.IsObject()) {
        Napi::Object object = types.As<Napi::Object>();
        Napi::Array names = object.GetPropertyNames();
        for (uint32_t i = 0; i < names.Length(); ++i) {
            global.Set(names.Get(i), object.Get(names.Get(i)));
        }
    }

    js = e.release();
    Engine& engine = *js;
    v8::TryCatch caught(engine.isolate);
    v8::Local<v8::Script> script;
    if (!v8::Script::Compile(context, text(engine.isolate, prismScript)).ToLocal(&script) ||
        script->Run(context).IsEmpty()) {
        report(engine, caught, "script");
        return false;
    }
    v8::Local<v8::Value> state;
    if (!context->Global()->Get(context, text(engine.isolate, "__prism")).ToLocal(&state) || !state->IsObject()) {
        ERR("PJS script did not create __prism");
        return false;
    }
    engine.state.Reset(engine.isolate, state.As<v8::Object>());

    // requestAdapter, requestDevice and pipeline creation resolve on later loop turns. Dawn
    // creates its Vulkan instance and device here, through the bridge, on OpenXR's terms.
    const double begin = seconds();
    for (;;) {
        const auto turn = engine.loop->RunOneIteration();
        if (failed(engine, context)) return false;
        v8::Local<v8::Value> ready;
        if (state.As<v8::Object>()->Get(context, text(engine.isolate, "ready")).ToLocal(&ready) && ready->IsTrue()) break;
        if (seconds() - begin > 20) {
            ERR("PJS script not ready after 20 s");
            return false;
        }
        if (turn != EventLoop::IterationResult::kRanTasks) usleep(1000);
    }
    v8::Local<v8::Value> frame;
    if (!state.As<v8::Object>()->Get(context, text(engine.isolate, "frame")).ToLocal(&frame) || !frame->IsFunction()) {
        ERR("PJS script has no frame function");
        return false;
    }
    engine.frame.Reset(engine.isolate, frame.As<v8::Function>());
    auto buffer = v8::ArrayBuffer::New(engine.isolate, sizeof(Frame));
    engine.bytes = buffer->Data();
    engine.data.Reset(engine.isolate, v8::Float32Array::New(buffer, 0, sizeof(Frame) / sizeof(float)));
    LOG("PJS ready in %.0f ms: V8 %s flags='%s'", (seconds() - begin) * 1e3, v8::V8::GetVersion(), PRISM_V8_FLAGS);
    return true;
}
} // namespace

const void* binding() { return &bridge::binding; }

bool init(XrInstance xr, XrSystemId id) {
    bridge::xr = xr;
    bridge::systemId = id;
#define GET(member, name) XR(xrGetInstanceProcAddr(xr, "xr" #name, reinterpret_cast<PFN_xrVoidFunction*>(&member)))
    PFN_xrGetVulkanGraphicsRequirements2KHR query;
    GET(query, GetVulkanGraphicsRequirements2KHR);
    GET(bridge::getPhysical, GetVulkanGraphicsDevice2KHR);
    GET(bridge::createInstance, CreateVulkanInstanceKHR);
    GET(bridge::createDevice, CreateVulkanDeviceKHR);
#undef GET
    XrGraphicsRequirementsVulkanKHR limits{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
    XR(query(xr, id, &limits));
    const auto version = XR_MAKE_VERSION(1, 1, 0);
    if (limits.minApiVersionSupported > version || limits.maxApiVersionSupported < version) return false;
    if (!start()) return false;
    if (!bridge::binding.instance || !bridge::binding.device || !bridge::queue || !bridge::originalDevice) {
        ERR("PJS missing shared enable2 device/queue");
        return false;
    }
    LOG("PJS Dawn Vulkan ready: enable2 instance, device, graphics queue");
    return true;
}

bool images(XrSwapchain eyes[2]) {
    if (width != 1280 || height != 1440 || (inner != 768 && inner != 640) || innerHeight != inner * 9 / 8) return false;
    for (unsigned e = 0; e < 2; ++e) {
        XrSwapchainImageVulkanKHR set[count]{};
        for (auto& image : set) image.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
        auto& n = bridge::available[e];
        XR(xrEnumerateSwapchainImages(eyes[e], count, &n, reinterpret_cast<XrSwapchainImageBaseHeader*>(set)));
        if (!n || n > count) return false;
        for (unsigned i = 0; i < n; ++i) {
            auto& dst = bridge::eye[e][i];
            dst.image = set[i].image;
            VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            ci.image = dst.image;
            ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            ci.format = VK_FORMAT_R8G8B8A8_UNORM;
            ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (!dst.image || vkCreateImageView(bridge::binding.device, &ci, nullptr, &dst.view) != VK_SUCCESS) return false;
        }
    }
    LOG("PJS acquired swapchains n=%u/%u script=JS passes=6 samples=1 inner=%dx%d resolve=%dx%d",
        bridge::available[0], bridge::available[1], inner, innerHeight, width, height);
    return true;
}

bool draw(const Frame& f, const uint32_t indices[2]) {
    if (!js || js->closed) return false;
    Engine& e = *js;
    v8::HandleScope scope(e.isolate);
    v8::Local<v8::Context> context = e.context.Get(e.isolate);
    bridge::Submission s{};
    for (unsigned eye = 0; eye < 2; ++eye) {
        if (indices[eye] >= bridge::available[eye]) return false;
        s.targets[eye] = &bridge::eye[eye][indices[eye]];
    }
    if (s.targets[0]->image == s.targets[1]->image) return false;
    memcpy(e.bytes, &f, sizeof f);
    v8::Local<v8::Value> argument = e.data.Get(e.isolate);
    v8::TryCatch caught(e.isolate);
    // The bridge binds the acquired eye images while Dawn records and submits this frame.
    bridge::current = &s;
    const bool called = !e.frame.Get(e.isolate)->Call(context, e.state.Get(e.isolate), 1, &argument).IsEmpty();
    e.loop->RunOneIteration();
    bridge::current = nullptr;
    if (!called) report(e, caught, "frame");
    const bool ok = called && !failed(e, context) && !bridge::bad && !s.invalid && s.first == 4 && s.resolved == 2 &&
                    s.submissions == 1;
    if (!ok || !(frames % 180)) {
        LOG("PJS frame=%u source=%u eyes=%u submission=%u slot=%u/%u bad=%d ok=%d", frames, s.first, s.resolved,
            s.submissions, indices[0], indices[1], bridge::bad, ok);
    }
    ++frames;
    profile::tick(frames);
    return ok;
}

void shutdownImages() {
    auto d = bridge::binding.device;
    if (d) {
        vkDeviceWaitIdle(d);
        for (auto& sets : bridge::eye) {
            for (auto& out : sets) {
                if (out.fb) vkDestroyFramebuffer(d, out.fb, nullptr);
                if (out.view) vkDestroyImageView(d, out.view, nullptr);
                out = {};
            }
        }
    }
}

void shutdown() {
    profile::write();
    if (js) js->closed = true;
    bridge::xr = XR_NULL_HANDLE;
    frames = 0;
}
} // namespace prism
