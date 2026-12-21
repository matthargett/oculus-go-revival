// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A running session is still READY until a frame completes. Publish only
// successful xrEndFrame calls (including zero-layer frames) to xrPollEvent.
// Keep display/focus and event delivery on the thread checking the surface.
struct PacificSessionSync {
    bool submitted;

    void begin() { __atomic_store_n(&submitted, false, __ATOMIC_RELEASE); }
    void complete() { __atomic_store_n(&submitted, true, __ATOMIC_RELEASE); }

    template<class S, class Transition>
    void poll(S *s, bool surface, Transition transition) const {
        if (!s->running || s->exitRequested) return;
        // READY cannot transition directly to STOPPING. On surface loss
        // goPollEvent will finish the shutdown sequence immediately.
        if (s->state == XR_SESSION_STATE_READY &&
            (!surface || __atomic_load_n(&submitted, __ATOMIC_ACQUIRE)))
            transition(s, XR_SESSION_STATE_SYNCHRONIZED);
        if (surface && s->state == XR_SESSION_STATE_SYNCHRONIZED)
            transition(s, XR_SESSION_STATE_VISIBLE);
        // goPollEvent then takes focus only when Android grants it.
    }
};
