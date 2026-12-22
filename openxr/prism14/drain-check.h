// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

namespace frame_history {
// LineageOS 21 frameworks/native, libs/nativewindow/include/system/window.h.
// The caller has already validated the AArch64 API 34 window layout.
// Use the same nine typed outputs as native_window_get_frame_timestamps.
// Asking for latch and first-refresh makes Surface refresh consumer events.
struct DrainCheck {
    static constexpr int64_t pending=-2; // INVALID is -1, never count it as pending.
    int rc{-1};
    int64_t acquire{},latch{},first{},dequeue{};

    template<class Window>
    void query(Window *window,int (*perform)(Window *,int,...),bool supported,uint64_t id) {
        *this={};
        if (!window || !perform || !supported || id<=2) return;
        auto *skip=static_cast<int64_t*>(nullptr);
        rc=perform(window,27,id-2,skip,&acquire,&latch,&first,skip,skip,skip,&dequeue,skip);
    }

    bool allows(int64_t start,int64_t submit,int64_t checked) const {
        // Reject invalid, missing, already consumed or recycled entries.
        // The producer fence must have signalled and the check itself must
        // still fit inside the original four-millisecond recovery window.
        return rc==0 && acquire>0 && acquire<=submit &&
            latch==pending && first==pending && dequeue==pending &&
            start>0 && submit>=start && checked>=submit && checked-start<=4000000;
    }
    static int state(int64_t t) { return t>0 ? 1 : (t==pending ? -2 : 0); }
};
}
