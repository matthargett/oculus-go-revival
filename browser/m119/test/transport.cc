// Small host doubles for the pinned methods inserted by check.py. No GL
// context or browser is instantiated. Track the cross-thread handoff, the
// exact upload/render order, which texture was drawn, and every Mojo reply.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <utility>
#include <vector>
#define IS_ANDROID 1
#define IS_WIN 0
#define BUILDFLAG(x) x
#define FROM_HERE 0
#define TRACE_EVENT0(...)
#define TRACE_EVENT1(...)
#define TRACE_COUNTER1(...)
#define TRACE_EVENT_INSTANT0(...)
#define TRACE_EVENT_INSTANT2(...)
#define DVLOG(x) if (true) {} else Silent()
struct Silent { template<typename T> Silent& operator<<(T) { return *this; } };
namespace base {
using RepeatingClosure = int;
using TimeDelta = int;
struct TimeTicks { static int Now() { return 1; } };
int Seconds(int s) { return s; }
}
namespace gfx {
struct Transform { void GetColMajorF(float (&uv)[16]) { uv[5] = 1; } };
struct Size {
  int x = 0, y = 0;
  int width() const { return x; }
  int height() const { return y; }
  bool IsEmpty() const { return x <= 0 || y <= 0; }
  bool operator!=(Size s) const { return x != s.x || y != s.y; }
};
}
enum {
  GL_TEXTURE_2D, GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_CULL_FACE,
  GL_SCISSOR_TEST, GL_POLYGON_OFFSET_FILL, GL_DEPTH_TEST, GL_BLEND,
  GL_FRAMEBUFFER_COMPLETE, GL_NO_ERROR,
};
int draw_target, viewport_w, viewport_h;
bool fbo_valid, gl_valid;
void glGenTextures(int, unsigned* value) { *value = 11; }
void glGenFramebuffersEXT(int, unsigned* value) { *value = 15; }
void glBindFramebufferEXT(int, int) {}
void glFramebufferTexture2DEXT(int, int, int, int target, int) {
  draw_target = target;
}
void glViewport(int, int, int w, int h) { viewport_w = w; viewport_h = h; }
void glDisable(int) {}
int glCheckFramebufferStatusEXT(int) { return fbo_valid ? GL_FRAMEBUFFER_COMPLETE : -1; }
void glFlush() {}
int glGetError() { return gl_valid ? GL_NO_ERROR : -1; }
namespace gpu {
struct SyncToken {
  bool valid = true;
  bool HasData() const { return true; }
  bool verified_flush() const { return valid; }
};
struct Mailbox { bool IsSharedImage() const { return true; } };
struct MailboxHolder {
  Mailbox mailbox;
  SyncToken sync_token;
  int texture_target = GL_TEXTURE_2D;
};
}
namespace gl {
struct SurfaceTexture {
  int latches = 0;
  int callback = 0;
  gfx::Size size;
  static SurfaceTexture* Create(unsigned id) {
    static SurfaceTexture texture;
    texture = {};
    assert(id == 11);
    return &texture;
  }
  bool is_null() const { return false; }
  SurfaceTexture& j_surface_texture() { return *this; }
  void SetFrameAvailableCallback(int f) { callback = f; }
  void SetDefaultBufferSize(int w, int h) { size = {w, h}; }
  void UpdateTexImage() { ++latches; }
  void GetTransformMatrix(float (&uv)[16]) {
    assert(latches > 0);
    uv[5] = -1;
    uv[13] = 0.75f;
  }
};
}
template<typename T> struct Ref {
  T* p;
  Ref(T* obj = nullptr) : p(obj) {}
  T* get() { return p; }
  operator bool() const { return p != nullptr; }
  T* operator->() const { return p; }
};
struct Producer {
  int copies = 0, sizes = 0;
  bool can_copy = true;
  gl::SurfaceTexture* consumer = nullptr;
  bool IsConnected() const { return consumer != nullptr; }
  void CreateSurface(gl::SurfaceTexture* s) { consumer = s; }
  int GetSurfaceHandle() const { return consumer ? 32 : 0; }
  void ResizeSurface(int w, int h) {
    assert(w == consumer->size.width() && h == consumer->size.height());
    ++sizes;
  }
  bool CopyMailboxToSurfaceAndSwap(const gpu::MailboxHolder&, gfx::Transform) {
    ++copies;
    return can_copy;
  }
};
struct Context {
  bool valid = true;
  bool MakeCurrent(void*) const { return valid; }
};
struct Renderer {
  int draws = 0;
  void Draw(unsigned id, const float (&uv)[16]) {
    ++draws;
    if (id == 11) {
      assert(uv[5] == -1 && uv[13] == 0.75f);
    } else {
      assert(id == 88 && uv[5] == 1);
    }
    assert(draw_target == 22 && viewport_w == 2048 && viewport_h == 1024);
  }
};
struct OpenXrGraphicsBindingOpenGLES {
  Producer producer;
  Context context;
  Renderer renderer;
  Ref<Producer> bridge_{&producer};
  Ref<Context> context_{&context};
  Ref<Renderer> renderer_{&renderer};
  Ref<void> surface_;
  Ref<gl::SurfaceTexture> consumer_;
  gfx::Size transfer{2048,1024}, producer_size_;
  unsigned external_texture_ = 0, back_buffer_fbo_ = 0;
  struct Image { unsigned openxr_texture = 22, shared_buffer_texture = 88; };
  std::vector<Image> color_swapchain_images_{1};
  bool has_active_swapchain_image() const { return true; }
  size_t active_swapchain_index() const { return 0; }
  gfx::Size GetTransferSize() const { return transfer; }
  gfx::Size GetSwapchainImageSize() const { return {2048,1024}; }
  bool PrepareSurface(base::RepeatingClosure);
  bool QueueMailbox(const gpu::MailboxHolder&);
  bool Render();
};
struct TimeSeries {
  void AddSample(int) {}
  void AddFrame(int) {}
};
struct Callback {
  bool active = false;
  operator bool() const { return active; }
  void Run(bool = true) { active = false; }
};
struct Sink {
  std::vector<int> events;
  void OnSubmitFrameTransferred(bool ok) { events.push_back(ok ? 1 : 0); }
  void OnSubmitFrameRendered() { events.push_back(2); }
};
enum class ExitXrPresentReason { kSubmitFrameFailed };
struct XRCompositorCommon {
  struct Info { int16_t frame_id = 0; } info;
  struct OutstandingFrame {
    Info* render_info_;
    bool surface_queued_ = false, waiting_for_webxr_ = true,
         webxr_submitted_ = false, waiting_for_overlay_ = false,
         overlay_submitted_ = false;
    int submit_frame_time_ = 0, sent_frame_data_time_ = 0, frame_ready_time_ = 0;
  };
  Sink client;
  Sink* submit_client_ = &client;
  bool surface_transport_ = true, webxr_has_pose_ = false;
  bool submitting = true;
  int submitted = 0, discarded = 0, exits = 0;
  Callback on_webxr_submitted_, overlay_submit_callback_;
  TimeSeries webxr_js_time_, webxr_gpu_time_, fps_meter_;
  std::optional<OutstandingFrame> pending_frame_;
  void Pose(int16_t id) {
    assert(!webxr_has_pose_ && !pending_frame_);
    info.frame_id = id;
    webxr_has_pose_ = true;
    pending_frame_.emplace(OutstandingFrame{&info});
  }
  void ClearPendingFrame() {
    if (pending_frame_ && !pending_frame_->webxr_submitted_) ++discarded;
    pending_frame_.reset();
  }
  void ExitPresent(ExitXrPresentReason) {
    ++exits;
    FailSurfaceFrame();
    pending_frame_.reset();
    submit_client_ = nullptr;
  }
  bool SubmitCompositedFrame() { ++submitted; return submitting; }
  bool BeginSurfaceFrame(int16_t);
  bool WaitingForSurfaceFrame() const;
  void SurfaceFrameReady();
  void FailSurfaceFrame();
  bool MarkFrameSubmitted(int16_t);
  void MaybeCompositeAndSubmit();
  void SubmitFrameMissing(int16_t, const gpu::SyncToken&);
};
struct Timer {
  bool running = false;
  template<typename T> void Start(int, int, T*, void (T::*)()) { running = true; }
  void Stop() { running = false; }
};
struct Api { bool HasPendingFrame() const { return true; } };
struct OpenXrRenderLoop : XRCompositorCommon {
  OpenXrGraphicsBindingOpenGLES binding;
  OpenXrGraphicsBindingOpenGLES* graphics_binding_ = &binding;
  Api api;
  Api* openxr_ = &api;
  bool context_provider_ = true;
  Callback surface_start_;
  Timer surface_timer_;
  void SubmitFrame(int16_t, const gpu::MailboxHolder&, base::TimeDelta);
  void OnSurfaceFrameAvailable();
  void SurfaceTimedOut();
  OpenXrRenderLoop() {
    fbo_valid = gl_valid = true;
    assert(binding.PrepareSurface(9));
    assert(binding.consumer_->callback == 9);
  }
};
// METHODS FROM CHROMIUM

int main() {
  OpenXrRenderLoop xr;
  xr.OnSurfaceFrameAvailable();
  assert(xr.binding.consumer_->latches == 0);
  for (int i = 0; i != 600; ++i) {
    const int id = (32760 + i) & 32767;
    if (i == 300) xr.binding.transfer = {1536, 768};
    xr.Pose(id);
    xr.SubmitFrame(id, {}, 0);
    assert(xr.WaitingForSurfaceFrame() && xr.webxr_has_pose_);
    xr.MaybeCompositeAndSubmit();
    xr.SubmitFrameMissing(id, {});
    assert(xr.submitted == i && xr.binding.renderer.draws == i);
    xr.OnSurfaceFrameAvailable();
    xr.OnSurfaceFrameAvailable();
    assert(xr.submitted == i + 1 && !xr.surface_timer_.running);
    assert(xr.binding.consumer_->latches == i + 1);
    assert(xr.binding.producer.copies == i + 1);
    assert(xr.binding.renderer.draws == i + 1);
    assert(xr.client.events == std::vector<int>({1,2}));
    xr.client.events.clear();
  }
  assert(xr.binding.producer.sizes == 2);
  xr.Pose(19);
  xr.SubmitFrameMissing(18, {});
  assert(xr.pending_frame_);
  xr.SubmitFrameMissing(19, {});
  assert(xr.discarded == 1 && xr.client.events.empty());
  xr.Pose(20);
  xr.SubmitFrame(19, {}, 0);
  xr.SubmitFrame(20, {}, 0);
  xr.SubmitFrame(20, {}, 0);
  assert(xr.binding.producer.copies == 601);
  xr.OnSurfaceFrameAvailable();
  assert(xr.client.events == std::vector<int>({0,2,0,2,1,2}));
  for (int failure = 0; failure < 11; ++failure) {
    OpenXrRenderLoop r;
    r.Pose(2);
    gpu::MailboxHolder m;
    switch (failure) {
      case 0: m.sync_token.valid = false; break;
      case 1: m.texture_target = -1; break;
      case 2: r.binding.transfer = {}; break;
      case 3: r.binding.transfer = {4097,1}; break;
      case 4: r.binding.producer.can_copy = false; break;
      case 5: r.binding.context.valid = false; break;
      case 6: fbo_valid = false; break;
      case 7: gl_valid = false; break;
      case 8: r.submitting = false; break;
    }
    r.SubmitFrame(2, m, 0);
    if (failure == 9) r.SurfaceTimedOut();
    if (failure == 10) r.context_provider_ = false;
    r.OnSurfaceFrameAvailable();
    r.FailSurfaceFrame();
    assert(r.exits == 1 && r.client.events == std::vector<int>({0,2}));
  }
  OpenXrRenderLoop shared;
  shared.binding.bridge_ = nullptr;
  assert(shared.binding.Render() && shared.binding.consumer_->latches == 0);
  std::puts("Transport harness passed 600 swaps, ID wrap, resize, missing and "
            "duplicate frames, 11 failures and shared-image draw.");
}
