// SPDX-License-Identifier: BSD-3-Clause
// Exercise the changed Blink methods without a browser. Stubs record IPC,
// script dispatch and GPU calls. test.py inserts the patched fragments.
#include <algorithm>
#include <cassert>
#include <memory>
#include <vector>

#define TEST(suite, name) void name()
#define EXPECT_TRUE assert
#define EXPECT_FALSE(x) assert(!(x))
#define TRACE_EVENT_INSTANT(category, name, ...) observe(__VA_ARGS__)
void observe(const char*, unsigned, const char* = "", size_t = 0) {}
struct Log {
  template <class T> Log& operator<<(T) { return *this; }
};
#define DVLOG(x) Log{}

namespace device {
struct LayerId {
  unsigned id = 0;
  static constexpr LayerId FromUnsafeValue(unsigned i) { return {i}; }
  unsigned GetUnsafeValue() const { return id; }
  bool operator==(LayerId rhs) const { return id == rhs.id; }
};
}
namespace gpu {
struct SyncToken {};
struct ClientSharedImage {
  static auto CreateForTesting() { return std::make_shared<ClientSharedImage>(); }
};
}
template <typename T> using Vector = std::vector<T>;
enum class XRSharedImageSource { kInvalid, kBaseLayer, kCamera, kCompositionLayer };
struct XRSharedImageData {
  XRSharedImageSource source;
  device::LayerId layer_id;
  std::shared_ptr<gpu::ClientSharedImage> shared_image;
  gpu::SyncToken sync_token;
};
struct XRLayer;
struct XRLayerSharedImageManager {
  Vector<XRSharedImageData> shared_images_;
  XRSharedImageData empty_{};
  void Reset();
  void SetSharedImages(XRLayer*, Vector<XRSharedImageData>);
  const XRSharedImageData& CameraSharedImage() const;
  const XRSharedImageData& LayerSharedImage(device::LayerId) const;
  bool HasLayerSharedImage(device::LayerId) const;
};
enum class XRLayerType { kProjectionLayer, kQuadLayer };
struct XRLayer {
  device::LayerId id;
  XRLayerSharedImageManager* mgr;
  XRLayerType type = XRLayerType::kProjectionLayer;
  device::LayerId layer_id() { return id; }
  XRLayerType LayerType() { return type; }
  bool HasSharedImage() { return mgr->HasLayerSharedImage(id); }
  const XRSharedImageData& SharedImage() { return mgr->LayerSharedImage(id); }
};
/*IMAGES*/
/*TEST*/
struct XRGraphicsBinding { enum class Api { kWebGPU, kWebGL }; };
struct FakeSession {
  XRLayerSharedImageManager layer_shared_image_manager_;
  XRLayer current{{2}, &layer_shared_image_manager_};
  XRLayer other{{3}, &layer_shared_image_manager_, XRLayerType::kQuadLayer};
  Vector<XRLayer*> active{&current, &other};
  auto& layers() { return active; }
  XRLayer* baseLayer() { return nullptr; }
  XRLayer* GetFirstLayer() { return active.front(); }
  FakeSession* xr_ = this;
  FakeSession* render_state_ = this;
  FakeSession* frameProvider() { return this; }
  bool DrawingIntoSharedBuffer() { return true; }
  bool LayerManager() { return manager; }
  void UpdateLayersBackend(bool) { ++updates; }
  void SubmitFrame(int) { ++missing; }
  void MaybeRequestFrame() { ++requests; }
  bool should_update_layers_backend_ = false, layers_enabled_ = false, manager = true;
  int requests = 0, missing = 0, updates = 0, callbacks = 0;
  XRGraphicsBinding::Api graphics_api_ = XRGraphicsBinding::Api::kWebGPU;
  void frame(Vector<XRSharedImageData> shared_images) {
    int transport_delegate = 0;
    /*FRAME*/
    ++callbacks;
  }
};

namespace wgpu {
struct DawnEncoderInternalUsageDescriptor { struct { bool useInternalUsages; } data; };
struct CommandEncoderDescriptor {
  DawnEncoderInternalUsageDescriptor* nextInChain;
  const char* label;
};
using CommandBuffer = int*;
struct CommandEncoder {
  CommandBuffer Finish() { return nullptr; }
  CommandEncoder& operator=(std::nullptr_t) { return *this; }
};
}
struct GPUTexture {
  int f = 1;
  int format() const { return f; }
};
struct Wrapped {
  XRLayer* target;
  int imports = 0, ends = 0;
  GPUTexture image;
  XRLayer* layer() { return target; }
  GPUTexture* GetCurrentTexture() {
    /*MAILBOX*/
    ++imports;
    return &image;
  }
  void OnFrameEnd() { ++ends; }
};
struct XRGPUTextureArraySwapChain {
  Wrapped* wrapped_swap_chain_;
  bool queried = true;
  int copies = 0, renders = 0, discards = 0, submits = 0;
  GPUTexture image;
  bool texture_was_queried() { return queried; }
  void ResetTextureQueried() { queried = false; }
  GPUTexture* GetCurrentTexture() { return &image; }
  auto device() { return this; }
  auto& GetHandle() { return *this; }
  auto& GetQueue() { return *this; }
  void Submit(unsigned, wgpu::CommandBuffer*) { ++submits; }
  wgpu::CommandEncoder CreateCommandEncoder(wgpu::CommandEncoderDescriptor*) { return {}; }
  void ClearCurrentTexture(wgpu::CommandEncoder) { ++discards; }
  void DirectCopy(wgpu::CommandEncoder, GPUTexture*, GPUTexture*) { ++copies; }
  void RenderCopy(wgpu::CommandEncoder, GPUTexture*, GPUTexture*) { ++renders; }
  void OnFrameEnd();
};
/*ARRAY*/

int main() {
  RequiresCurrentImageForMatchingLayer();
  auto image = [](XRSharedImageSource src, unsigned id) {
    return XRSharedImageData{src, {id}, gpu::ClientSharedImage::CreateForTesting(), {}};
  };
  auto current = image(XRSharedImageSource::kCompositionLayer, 2);
  auto stale = image(XRSharedImageSource::kCompositionLayer, 1);
  auto camera = image(XRSharedImageSource::kCamera, 0);
  auto base = image(XRSharedImageSource::kBaseLayer, 0);
  FakeSession s;
  s.should_update_layers_backend_ = true;
  s.frame({});
  assert(s.updates == 1);
  s.frame({});
  s.frame({stale});
  s.frame({camera, stale});
  s.frame({base});
  assert(!s.callbacks && s.missing == 5 && s.requests == 5);
  assert(s.layer_shared_image_manager_.shared_images_.empty());
  s.frame({current});
  assert(s.callbacks == 1 && s.missing == 5 && s.requests == 5);

  Wrapped destination{.target=&s.current};
  XRGPUTextureArraySwapChain array{.wrapped_swap_chain_=&destination};
  s.layer_shared_image_manager_.Reset();  // loss after admission
  array.OnFrameEnd();
  assert(!array.queried && !destination.imports && destination.ends == 1);
  assert(!array.copies && !array.renders && array.discards == 1 && array.submits == 1);
  s.manager = false;
  s.frame({base});  // a valid fallback to the first layer, without a layer manager
  assert(s.callbacks == 2);
  array.queried = true;
  array.OnFrameEnd();
  assert(array.queried && array.copies == 1 && array.discards == 2);
  destination.image.f = 2;
  array.OnFrameEnd();
  assert(array.renders == 1 && array.discards == 3 && array.submits == 3);
  array.queried = false;
  array.OnFrameEnd();
  assert(destination.ends == 4 && destination.imports == 2 && array.submits == 3);
  s.graphics_api_ = XRGraphicsBinding::Api::kWebGL;
  s.frame({stale});
  assert(s.callbacks == 3);
  s.frame({});
  assert(s.missing == 6 && s.requests == 5);
}
