// SPDX-License-Identifier: BSD-3-Clause
// Host fixture for test_foreground.py. Replaced bodies come directly from
// the patched Blink sources. The scheduler clock and owner are test doubles.
#include <algorithm>
#include <cassert>
#include <functional>
#include <memory>
#include <utility>
#define CHECK_GT(a, b) assert((a) > (b))
namespace base {
struct ScopedClosureRunner {
    std::function<void()> callback;
    ScopedClosureRunner() = default;
    explicit ScopedClosureRunner(std::function<void()> fn) : callback(std::move(fn)) {}
    ScopedClosureRunner(ScopedClosureRunner&&) = default;
    ScopedClosureRunner& operator=(ScopedClosureRunner&&) = default;
    explicit operator bool() const { return !!callback; }
    void RunAndReset() { if (callback) std::exchange(callback, {})(); }
    ~ScopedClosureRunner() { RunAndReset(); }
};
template<class T>
auto BindOnce(void (T::*fn)(), std::weak_ptr<T> weak) {
    return [fn,weak]() { if (auto p = weak.lock()) ((*p).*fn)(); };
}
}  // namespace base
struct PolicyUpdater {};
struct Clock { int now=0; int NowTicks() const { return now; } };
struct Timer { int due=0; void Stop(){ due=0; } };
struct PageSchedulerImpl : std::enable_shared_from_this<PageSchedulerImpl> {
    Clock clock;
    Clock* main_thread_scheduler_=&clock;
    Timer update_frozen_state_timer_;
    int page_visibility_changed_time_=0, audio_state_changed_time_=0;
    int last_visible_webxr_end_=0, delay_for_background_tab_freezing_=60;
    unsigned visible_webxr_sessions_=0;
    bool frozen=false;
    bool IsFrozen() const { return frozen; }
    auto GetWeakPtr(){ return weak_from_this(); }
    base::ScopedClosureRunner AcquireVisibleWebXRSession();
    void ReleaseVisibleWebXRSession();
    void UpdateFrozenState(PolicyUpdater&) {
        // GATE
        update_frozen_state_timer_.due =
        // EXPIRY
        ;
    }
    void background() { PolicyUpdater p; UpdateFrozenState(p); }
    void wait(int seconds) {
        clock.now+=seconds;
        if (update_frozen_state_timer_.due && clock.now>=update_frozen_state_timer_.due)
            frozen=true;
    }
};
// METHODS
enum class XRVisibilityState { HIDDEN, VISIBLE_BLURRED, VISIBLE };
struct Scheduler { PageSchedulerImpl* page; PageSchedulerImpl* GetPageScheduler(){ return page; } };
struct Frame { Scheduler scheduler; bool attached=true; Scheduler* GetFrameScheduler(){ return attached?&scheduler:nullptr; } };
struct LocalDOMWindow { Frame* frame; Frame* GetFrame(){ return frame; } };
template<class T> T* To(T* ptr){ return ptr; }
struct Session {
    base::ScopedClosureRunner visible_webxr_session_;
    bool immersive_=false, ended_=false;
    LocalDOMWindow* context;
    Session(bool immersive, LocalDOMWindow* ctx) : immersive_(immersive), context(ctx) {}
    LocalDOMWindow* GetExecutionContext(){ return context; }
    bool immersive() const {return immersive_;}
    void update(XRVisibilityState state=XRVisibilityState::VISIBLE) {
        if (ended_) return;
        // VISIBILITY
    }
    void end() {
        if (ended_) return;
        // END
    }
};

int main() {
    using State = XRVisibilityState;
    auto ordinary=std::make_shared<PageSchedulerImpl>();
    Frame f{{ordinary.get()}};
    LocalDOMWindow ctx{&f};
    Session inline_session(false,&ctx), detached(true,nullptr);
    inline_session.update();
    detached.update();
    f.attached=false;
    Session detaching(true,&ctx);
    detaching.update();
    f.attached=true;
    ordinary->background();
    ordinary->wait(59); assert(!ordinary->frozen);
    ordinary->wait(1); assert(ordinary->frozen);
    auto page=std::make_shared<PageSchedulerImpl>();
    f.scheduler.page=page.get();
    Session a(true,&ctx), b(true,&ctx);
    page->background();
    page->wait(59);
    a.update(); a.update();
    assert(page->visible_webxr_sessions_==1);
    page->background(); page->wait(120);
    assert(!page->frozen);
    a.update(State::VISIBLE_BLURRED);
    assert(page->visible_webxr_sessions_==0);
    page->wait(59); assert(!page->frozen);
    a.update(); b.update();
    assert(page->visible_webxr_sessions_==2);
    a.update(State::HIDDEN); a.end(); a.update();
    assert(page->visible_webxr_sessions_==1);
    page->wait(90); assert(!page->frozen);
    b.context=nullptr; b.end(); b.end();
    assert(page->visible_webxr_sessions_==0);
    page->wait(59); assert(!page->frozen);
    page->wait(1); assert(page->frozen);
    auto explicit_page=std::make_shared<PageSchedulerImpl>();
    auto explicit_token=explicit_page->AcquireVisibleWebXRSession();
    explicit_page->frozen=true;
    explicit_token.RunAndReset(); assert(explicit_page->frozen);
    auto late=explicit_page->AcquireVisibleWebXRSession();
    explicit_page.reset(); late.RunAndReset();
}
