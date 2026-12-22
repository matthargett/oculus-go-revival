// SPDX-License-Identifier: BSD-3-Clause
// Host doubles for selected functions extracted from the Chromium draft.
// No Android compositor, Mojo transport, Blink GC, or video task runner.
#include <algorithm>
#include <cassert>
#include <memory>
#include <vector>

#define DCHECK_CALLED_ON_VALID_THREAD(thread)
#define CHECK_GT(a, b) assert((a) > (b))
using wtf_size_t = size_t;

struct WebMediaPlayerMS : std::enable_shared_from_this<WebMediaPlayerMS> {
  unsigned immersive_media_consumers_ = 0;
  bool hidden_without_picture_in_picture_ = true;
  bool frame_closed_ = false;
  int transitions = 0;
  bool ShouldSuspendFrameDelivery() const;
  void UpdateFrameDelivery() { ++transitions; }
  void OnImmersiveMediaLayerChanged(bool);
  auto AsWeakPtr() { return weak_from_this(); }
};
using WebMediaPlayer = WebMediaPlayerMS;
struct PlayerRef {
  std::weak_ptr<WebMediaPlayer> weak;
  PlayerRef(std::weak_ptr<WebMediaPlayer> value) : weak(value) {}
  WebMediaPlayer* get() const { return weak.lock().get(); }
  explicit operator bool() const { return !weak.expired(); }
  WebMediaPlayer* operator->() const { return get(); }
};
struct XRLayer {
  int id;
  int layer_id() const { return id; }
};
struct RenderState {
  std::vector<XRLayer*> active;
  bool HasLayer(XRLayer* layer) {
    return std::find(active.begin(), active.end(), layer) != active.end();
  }
  const auto& layers() const { return active; }
};
enum class XRVisibilityState { VISIBLE, HIDDEN };
struct XRSession {
  struct MediaConsumer {
    int id;
    PlayerRef player;
  };
  struct Entries : std::vector<MediaConsumer> {
    void EraseAt(size_t i) { erase(begin() + i); }
  } media_consumers_;
  bool ended_ = false;
  bool presenting = false;
  bool immersive() const { return presenting; }
  XRVisibilityState visibility_state_ = XRVisibilityState::VISIBLE;
  RenderState state;
  RenderState* render_state_ = &state;
  void SetMediaLayerPlayer(XRLayer*, WebMediaPlayer*);
  void ReleaseInactiveMediaLayers();
};

#include "logic.inc"

int main() {
  XRSession session;
  XRLayer left{1}, right{2}, detached{3};
  session.state.active = {&left, &right};
  auto a = std::make_shared<WebMediaPlayer>();
  auto b = std::make_shared<WebMediaPlayer>();
  session.SetMediaLayerPlayer(&left, a.get());  // Inline.
  session.presenting = true;
  session.SetMediaLayerPlayer(&detached, a.get());
  assert(a->ShouldSuspendFrameDelivery() && a->transitions == 0);

  session.SetMediaLayerPlayer(&left, a.get());
  session.SetMediaLayerPlayer(&left, a.get());
  session.SetMediaLayerPlayer(&right, a.get());
  assert(a->immersive_media_consumers_ == 2 && a->transitions == 1);
  assert(!a->ShouldSuspendFrameDelivery() && b->ShouldSuspendFrameDelivery());
  session.state.active = {&right};
  session.ReleaseInactiveMediaLayers();
  assert(a->immersive_media_consumers_ == 1 && a->transitions == 1);
  session.SetMediaLayerPlayer(&right, b.get());
  assert(a->ShouldSuspendFrameDelivery() && !b->ShouldSuspendFrameDelivery());
  session.SetMediaLayerPlayer(&right, nullptr);
  assert(b->ShouldSuspendFrameDelivery());

  session.SetMediaLayerPlayer(&right, b.get());
  b.reset();  // Replacing a destroyed player must not dereference it.
  session.SetMediaLayerPlayer(&right, a.get());
  assert(!a->ShouldSuspendFrameDelivery());
  session.visibility_state_ = XRVisibilityState::HIDDEN;
  session.ReleaseInactiveMediaLayers();
  session.SetMediaLayerPlayer(&right, a.get());
  assert(a->ShouldSuspendFrameDelivery() && session.media_consumers_.empty());

  session.visibility_state_ = XRVisibilityState::VISIBLE;
  session.SetMediaLayerPlayer(&right, a.get());
  a->frame_closed_ = true;
  assert(a->ShouldSuspendFrameDelivery());
  a->frame_closed_ = false;
  assert(!a->ShouldSuspendFrameDelivery());
  session.ended_ = true;
  session.ReleaseInactiveMediaLayers();
  session.SetMediaLayerPlayer(&right, a.get());
  assert(a->ShouldSuspendFrameDelivery() && a->immersive_media_consumers_ == 0);
  a->hidden_without_picture_in_picture_ = false;
  assert(!a->ShouldSuspendFrameDelivery());
}
