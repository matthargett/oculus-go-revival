// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Include after android_native_app_glue.h. Runs only on the native looper.
// Only a game's explicitly accepted D-pad keys may skip the IME round trip.
namespace gamepad_input {
inline bool dpad(const AInputEvent* e) {
    if(AInputEvent_getType(e)!=AINPUT_EVENT_TYPE_KEY ||
       (AInputEvent_getSource(e)&AINPUT_SOURCE_GAMEPAD)!=AINPUT_SOURCE_GAMEPAD) return false;
    switch(AKeyEvent_getKeyCode(e)){
        case AKEYCODE_DPAD_UP: case AKEYCODE_DPAD_DOWN:
        case AKEYCODE_DPAD_LEFT: case AKEYCODE_DPAD_RIGHT: return true;
        default: return false;
    }
}
template <class Accept>
inline void dispatch(android_app* app, Accept accept) {
    AInputQueue* q=app->inputQueue;
    AInputEvent* e=nullptr;
    while(q && app->inputQueue==q && !app->destroyRequested && AInputQueue_getEvent(q,&e)>=0){
        bool handled=app->activityState==APP_CMD_RESUME && dpad(e) && accept(e);
        if(!handled){
            // On true, preDispatch has taken ownership. Never touch e again.
            if(AInputQueue_preDispatchEvent(q,e))continue;
            handled=app->onInputEvent && app->onInputEvent(app,e)!=0;
        }
        // The queue is valid through this callback. Finish even if a key
        // requested exit. Queue replacement runs on this same looper.
        AInputQueue_finishEvent(q,e,handled?1:0);
    }
}
}
