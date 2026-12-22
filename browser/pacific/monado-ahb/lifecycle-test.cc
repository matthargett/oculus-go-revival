// SPDX-License-Identifier: BSD-3-Clause
// Exercise the actual patched methods with a fake runtime, GL and GPU process.
// verify.py supplies the bodies from a private, hash-checked patch application.
#include "device/vr/openxr/android/openxr_monado_ahb.h"

#include <cassert>
#include <memory>
#include <utility>
#include <vector>

namespace device {
enum Event { kClear, kAcquire, kFlush, kImport, kUpdate, kWait, kSubmit };
std::vector<Event> events;
bool fences = true, acquire_ok = true, producer_ok = true, import_ok = true;
bool fbo_ok = true, auto_tokens = false, enabled = true, null_export = false;
int refs = 0, private_allocations = 0, verified = 0;
char identity;
AHardwareBuffer* current = reinterpret_cast<AHardwareBuffer*>(&identity);
AHardwareBuffer_Desc desc{};
struct Logger {
  template <typename T>
  Logger& operator<<(const T&) { return *this; }
};
#define LOG(...) Logger{}
#define TRACE_EVENT_INSTANT(...) events.push_back(kSubmit)
#define CHECK(x) assert(x)
#define CHECK_EQ(a, b) assert((a) == (b))
using GLuint = unsigned;
using GLfloat = float;
enum {
  GL_COLOR_ATTACHMENT0, GL_FRAMEBUFFER, GL_TEXTURE_2D, GL_FRAMEBUFFER_COMPLETE,
  GL_SCISSOR_TEST, GL_FALSE, GL_TRUE, GL_COLOR_CLEAR_VALUE, GL_COLOR_BUFFER_BIT,
  GL_NO_ERROR
};
void glGenFramebuffersEXT(int, GLuint* p) { *p = 1; }
void glDeleteFramebuffersEXT(int, GLuint*) {}
void glFramebufferTexture2DEXT(int, int, int, GLuint texture, int) {
  assert(texture == 77);
}
int glCheckFramebufferStatusEXT(int) { return fbo_ok ? GL_FRAMEBUFFER_COMPLETE : 0; }
void glGetFloatv(int, GLfloat* p) { for (int i = 0; i < 4; ++i) p[i] = 1.f; }
void glClearColor(float, float, float, float) {}
void glClear(int) { events.push_back(kClear); }
int glGetError() { return GL_NO_ERROR; }
void glFlush() { events.push_back(kFlush); }
void glDeleteTextures(int, GLuint*) {}

struct Size {
  int w = 2560, h = 1440;
  bool operator==(const Size&) const = default;
  int width() const { return w; }
  int height() const { return h; }
  bool IsEmpty() const { return !w || !h; }
};
namespace base::android {
struct ScopedHardwareBufferHandle {
  AHardwareBuffer* ptr = nullptr;
  static ScopedHardwareBufferHandle Adopt(AHardwareBuffer* p) {
    ScopedHardwareBufferHandle out;
    out.ptr = p;
    return out;
  }
  ScopedHardwareBufferHandle() = default;
  ScopedHardwareBufferHandle(ScopedHardwareBufferHandle&& other) {
    ptr = std::exchange(other.ptr, nullptr);
  }
  ScopedHardwareBufferHandle& operator=(ScopedHardwareBufferHandle&& other) {
    reset();
    ptr = std::exchange(other.ptr, nullptr);
    return *this;
  }
  ScopedHardwareBufferHandle Clone() const { ++refs; return Adopt(ptr); }
  AHardwareBuffer_Desc Describe() const { return desc; }
  AHardwareBuffer* get() const { return ptr; }
  void reset() { if (std::exchange(ptr, nullptr)) --refs; }
  ~ScopedHardwareBufferHandle() { reset(); }
};
}  // namespace base::android
namespace gfx {
struct GpuFence {};
struct GpuMemoryBufferHandle {
  int type;
  base::android::ScopedHardwareBufferHandle android_hardware_buffer;
};
constexpr int ANDROID_HARDWARE_BUFFER = 1;
struct ColorSpace {
  enum class PrimaryID { BT709 };
  enum class TransferID { LINEAR };
  ColorSpace(PrimaryID, TransferID) {}
};
}  // namespace gfx
namespace gl {
struct ScopedFramebufferBinder { explicit ScopedFramebufferBinder(int) {} };
struct ScopedColorMask { ScopedColorMask(int, int, int, int) {} };
struct ScopedCapability { ScopedCapability(int, int) {} };
struct GLFence {
  static bool IsGpuFenceSupported() { return fences; }
  static std::unique_ptr<GLFence> CreateForGpuFence() {
    events.push_back(kAcquire);
    return std::make_unique<GLFence>();
  }
  std::unique_ptr<gfx::GpuFence> GetGpuFence() {
    return acquire_ok ? std::make_unique<gfx::GpuFence>() : nullptr;
  }
  static std::unique_ptr<GLFence> CreateFromGpuFence(gfx::GpuFence&) {
    return producer_ok ? std::make_unique<GLFence>() : nullptr;
  }
  void ServerWait() { events.push_back(kWait); }
};
}  // namespace gl
namespace viz {
enum class SinglePlaneFormat { kRGBA_8888 };
}  // namespace viz
namespace gpu {
enum {
  SHARED_IMAGE_USAGE_GLES2_READ = 1, SHARED_IMAGE_USAGE_WEBGPU_READ = 2,
  SHARED_IMAGE_USAGE_WEBGPU_WRITE = 4
};
struct SyncToken {
  int n = 0;
  bool HasData() const { return n > 0; }
  void Clear() { n = 0; }
};
struct Image {
  gfx::GpuMemoryBufferHandle owner;
  uint32_t GetTextureTarget() { return GL_TEXTURE_2D; }
  void UpdateDestructionSyncToken(SyncToken) {}
  SyncToken BackingWasExternallyUpdated(std::unique_ptr<gfx::GpuFence> fence) {
    assert(fence);
    events.push_back(kUpdate);
    return {auto_tokens ? 0 : 11};
  }
};
struct SharedImageInterface {
  struct Descriptor {
    viz::SinglePlaneFormat format;
    Size size;
    gfx::ColorSpace color;
    int usage;
    const char* name;
    int layers;
  };
  std::shared_ptr<Image> CreateSharedImage(Descriptor d, gfx::GpuMemoryBufferHandle h) {
    assert(d.size == Size() && d.layers == 1 && d.usage == 7);
    assert(h.android_hardware_buffer.get() == current);
    events.push_back(kImport);
    if (!import_ok) return {};
    auto out = std::make_shared<Image>();
    out->owner = std::move(h);
    return out;
  }
  void VerifySyncToken(SyncToken& t) { assert(t.n == 11); ++verified; }
  SyncToken GenVerifiedSyncToken() { return {12}; }
};
}  // namespace gpu
namespace mojom {
enum class XRLayerLayout { kStereoLeftRight, kStereo };
}
struct OpenXrSwapchainInfo {
  GLuint openxr_texture = 77;
  bool uses_runtime_buffer = false;
  Size shared_buffer_size;
  std::shared_ptr<gpu::Image> shared_image = std::make_shared<gpu::Image>();
  base::android::ScopedHardwareBufferHandle scoped_ahb_handle;
  gpu::SyncToken sync_token;
  struct { GLuint id = 89; } shared_buffer_texture;
  std::unique_ptr<int> local_eglimage;
  void Clear();
};
struct OpenXrCompositionLayer {
  enum class Type { kProjection, kCube };
  Type type_ = Type::kProjection;
  Type type() const { return type_; }
  struct { bool using_shared_images = true, disable_direct = false; } data;
  struct {
    bool is_static = false, needs_raster_access = false;
    mojom::XRLayerLayout layout = mojom::XRLayerLayout::kStereoLeftRight;
  } ro;
  struct { float opacity = 1; bool force_mono_presentation = false; } rw;
  auto& read_only_data() { return ro; }
  auto& mutable_data() { return rw; }
  OpenXrSwapchainInfo info;
  bool waited = true, array = false, shared_array = false;
  int layer_id = 5;
  Size transfer, target;
  int GetLayerId() { return layer_id; }
  XrSwapchain color_swapchain() { return XR_NULL_HANDLE; }
  bool has_active_swapchain_image() { return waited; }
  OpenXrSwapchainInfo* GetActiveSwapchainImage() { return waited ? &info : nullptr; }
  uint32_t waited_image_index() { assert(waited); return 2; }
  bool SwapchainUsesTextureArray() { return array; }
  bool SharedImageUsesTextureArray() { return shared_array; }
  Size GetTransferSize() { return transfer; }
  Size GetSwapchainImageSize() { return target; }
};
auto& GetOpenGLESLayerData(OpenXrCompositionLayer& layer) { return layer.data; }
using LayerId = int;
XrResult XRAPI_PTR Export(XrSwapchain, uint32_t index, AHardwareBuffer** buffer) {
  assert(index == 2);
  if (!enabled) return XR_ERROR_FUNCTION_UNSUPPORTED;
  if (!null_export) {
    *buffer = current;
    ++refs;
  }
  return XR_SUCCESS;
}
struct OpenXrGraphicsBindingOpenGLES {
  bool IsWebGPUSession() const { return gpu_session; }
  bool gpu_session = true, webxr_visible_ = true, overlay_visible_ = false;
  bool producer_fence_supported_ = true, producer_waited_ = false;
  bool runtime_buffer_exposed_ = false;
  OpenXrCompositionLayer* current_layer = nullptr;
  OpenXrCompositionLayer* GetCompositionLayer(int id) {
    return current_layer && current_layer->layer_id == id ? current_layer : nullptr;
  }
  /* RETIRE */
  std::vector<int> layers_sequence_{5};
  monado_ahb::GetBuffer get_runtime_buffer_ = &Export;
  bool CanUseRuntimeBuffer(OpenXrCompositionLayer&) const;
  bool ImportRuntimeBuffer(OpenXrCompositionLayer&, OpenXrSwapchainInfo&,
                           gpu::SharedImageInterface*);
  void OnSwapchainImageReady(OpenXrCompositionLayer&, gpu::SharedImageInterface*);
  bool WaitOnFence(OpenXrCompositionLayer&, gfx::GpuFence&);
  void ResizeSharedBuffer(OpenXrCompositionLayer&, OpenXrSwapchainInfo& info,
                          gpu::SharedImageInterface*) {
    assert(!info.uses_runtime_buffer);
    info.shared_image.reset();
    info.scoped_ahb_handle.reset();
    ++private_allocations;
  }
  bool RenderLayer(OpenXrCompositionLayer& layer) {
    auto* swap_chain_info = layer.GetActiveSwapchainImage();
    /* RENDER */
    return false;
  }
};
enum class ExitXrPresentReason { kSubmitFrameFailed };
struct Visibility {
  OpenXrGraphicsBindingOpenGLES* graphics_binding_;
  bool is_presenting_ = true;
  int overlay_writes = 0;
  void ExitPresent(ExitXrPresentReason) { is_presenting_ = false; }
  void SetOverlayAndWebXRVisibility(bool overlay_visible, bool webxr_visible) {
    /* VISIBILITY */
    if (overlay_visible) ++overlay_writes;
  }
};
struct OpenXrRenderLoop : Visibility {
  struct Info { int16_t frame_id = 17; } info;
  struct Pending {
    Info* render_info_;
    bool sent_to_webxr_ = true;
    bool waiting_for_webxr_ = true;
    uint64_t runtime_epoch_ = 1;
    LayerId runtime_layer_ = 5;
    uint32_t runtime_slot_ = 2;
    bool runtime_queued_ = false;
  } frame{&info};
  struct Client {
    int rejected = 0;
    void OnSubmitFrameTransferred(bool ok, std::vector<LayerId>) { assert(!ok); }
    void OnSubmitFrameRendered() { ++rejected; }
  } client;
  Client* submit_client_ = &client;
  Pending* pending_frame_ = &frame;
  bool CheckRuntimeSubmission(int16_t, const std::vector<LayerId>&, uint64_t, bool);
  void Missing(int16_t frame_index) {
    /* MISSING */
    frame.waiting_for_webxr_ = false;
  }
};
/* SUBMISSION */
#define BUILDFLAG(x) 1
/* CLEAR */
/* INITIALIZE */
/* IMPORT */
/* WAIT */
/* READY */
}  // namespace device

int main() {
  using namespace device;
  desc.width = 2560;
  desc.height = 1440;
  desc.layers = 1;
  desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
  desc.usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT |
               AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
  gpu::SharedImageInterface sii;
  gfx::GpuFence fence;
  {
    OpenXrGraphicsBindingOpenGLES binding;
    OpenXrCompositionLayer layer;
    auto& info = layer.info;
    assert(!binding.MustRetireRuntimeBuffers(true, true));
    binding.OnSwapchainImageReady(layer, &sii);
    assert(events == std::vector<Event>({kClear,kAcquire,kFlush,kImport,kUpdate}));
    assert(refs == 2 && verified == 1 && info.shared_buffer_texture.id == 0);
    binding.current_layer = &layer;
    OpenXrRenderLoop loop{{&binding}};
    loop.Missing(16);
    assert(loop.frame.waiting_for_webxr_);
    assert(!loop.CheckRuntimeSubmission(16,{5},0,false));
    assert(loop.CheckRuntimeSubmission(17,{5},0,false));
    assert(!loop.CheckRuntimeSubmission(17,{5},0,false));
    assert(loop.client.rejected == 2);
    loop.Missing(17);
    assert(loop.frame.waiting_for_webxr_);
    assert(!loop.CheckRuntimeSubmission(17,{5},0,true));
    assert(loop.CheckRuntimeSubmission(17,{5},1,true));
    // Replace pending frame A by B using the very same 16-bit frame ID.
    ++loop.frame.runtime_epoch_;
    loop.frame.runtime_queued_ = false;
    assert(!loop.CheckRuntimeSubmission(17,{5},1,true));
    assert(loop.CheckRuntimeSubmission(17,{5},0,false));
    assert(!loop.CheckRuntimeSubmission(17,{5},1,true));
    assert(loop.CheckRuntimeSubmission(17,{5},2,true));
    assert(loop.is_presenting_);
    loop.frame.runtime_slot_ = 1;
    assert(!loop.CheckRuntimeSubmission(17,{5},2,true));
    assert(!loop.is_presenting_);
    OpenXrRenderLoop wrong_layer{{&binding}};
    assert(!wrong_layer.CheckRuntimeSubmission(17,{3},0,false));
    assert(!wrong_layer.is_presenting_);
    assert(binding.WaitOnFence(layer, fence));
    assert(binding.RenderLayer(layer));
    assert(events.back() == kSubmit);
    events.clear();
    auto_tokens = true;
    binding.OnSwapchainImageReady(layer, &sii);
    assert(events == std::vector<Event>({kAcquire,kFlush,kUpdate}));
    assert(refs == 2 && info.sync_token.n == 12);
    assert(binding.WaitOnFence(layer, fence));
    assert(binding.RenderLayer(layer));
    binding.OnSwapchainImageReady(layer, &sii);
    assert(binding.WaitOnFence(layer, fence));
    binding.overlay_visible_ = true;
    assert(!binding.RenderLayer(layer));
    binding.OnSwapchainImageReady(layer, &sii);
    assert(!info.uses_runtime_buffer && refs == 0 && private_allocations == 1);
    // A client could still hold a mailbox even after all local references
    // disappeared. A late overlay must never paint into its former AHB.
    Visibility view{&binding};
    view.SetOverlayAndWebXRVisibility(false, true);
    assert(view.is_presenting_);
    assert(binding.MustRetireRuntimeBuffers(false, false));
    view.SetOverlayAndWebXRVisibility(true, true);
    assert(!view.is_presenting_ && view.overlay_writes == 0);
  }
  for (auto* flag : {&enabled, &fbo_ok, &fences, &acquire_ok, &import_ok, &null_export}) {
    *flag = !*flag;
    OpenXrGraphicsBindingOpenGLES binding;
    OpenXrCompositionLayer layer;
    binding.OnSwapchainImageReady(layer, &sii);
    assert(!layer.info.uses_runtime_buffer && refs == 0);
    *flag = !*flag;
  }
  {
    OpenXrGraphicsBindingOpenGLES b;
    OpenXrCompositionLayer l;
    auto no = [&](auto& x, auto value) {
      auto before = x;
      x = value;
      assert(!b.CanUseRuntimeBuffer(l));
      x = before;
      assert(b.CanUseRuntimeBuffer(l));
    };
    no(l.waited,false);
    no(l.array,true);
    no(l.shared_array,true);
    no(l.type_,OpenXrCompositionLayer::Type::kCube);
    no(l.ro.is_static,true);
    no(l.ro.needs_raster_access,true);
    no(l.rw.opacity,.9f);
    no(l.rw.force_mono_presentation,true);
    no(l.transfer.w,1280);
    no(l.target.h,720);
    no(b.producer_fence_supported_,false);
    no(b.overlay_visible_,true);
    no(b.webxr_visible_,false);
    no(b.gpu_session,false);
    no(b.layers_sequence_,std::vector<int>{5,6});
    no(b.layers_sequence_,std::vector<int>{});
    no(b.get_runtime_buffer_,nullptr);
    for (int i=0; i<5; ++i) {
      auto bad = desc;
      if (i == 0) bad.layers = 2;
      if (i == 1) bad.usage |= AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT;
      if (i == 2) bad.usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
      if (i == 3) bad.format = 0;
      if (i == 4) bad.width = 5;
      assert(!monado_ahb::Compatible(bad, 2560, 1440));
    }
    b.OnSwapchainImageReady(l, &sii);
    producer_ok = false;
    assert(!b.WaitOnFence(l, fence));
    assert(!b.RenderLayer(l));
    l.info.Clear();
    assert(!l.info.uses_runtime_buffer && refs == 0);
  }
}
