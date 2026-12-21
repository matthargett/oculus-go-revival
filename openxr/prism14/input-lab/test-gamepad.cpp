// SPDX-License-Identifier: GPL-2.0-only
// Fake NDK queue contract, including IME ownership and synchronous exit.
#include <cassert>
#include <cstdio>
enum {
    AINPUT_EVENT_TYPE_KEY=1, AINPUT_EVENT_TYPE_MOTION=2,
    APP_CMD_RESUME=11, APP_CMD_PAUSE=13,
    AINPUT_SOURCE_KEYBOARD=0x101, AINPUT_SOURCE_GAMEPAD=0x401,
    AKEYCODE_DPAD_UP=19,AKEYCODE_DPAD_DOWN,AKEYCODE_DPAD_LEFT,AKEYCODE_DPAD_RIGHT,
    AKEYCODE_DPAD_CENTER, AKEYCODE_BUTTON_MODE=110
};
struct AInputEvent {
    int type=AINPUT_EVENT_TYPE_KEY,source=0x501,code=AKEYCODE_DPAD_RIGHT;
    bool pre=true;
    int preCalls{},callbacks{},finished{},direct{},handled{};
};
struct AInputQueue { AInputEvent events[3];int cursor=0,count=1; };
struct android_app {
    AInputQueue *inputQueue;
    int (*onInputEvent)(android_app*,AInputEvent*);
    int activityState=APP_CMD_RESUME;
    bool destroyRequested=false;
};
int AInputQueue_getEvent(AInputQueue* q,AInputEvent **e){
    if(q->cursor==q->count)return -1;
    *e=&q->events[q->cursor++];return 0;
}
int AInputEvent_getType(const AInputEvent* e){return e->type;}
int AInputEvent_getSource(const AInputEvent* e){return e->source;}
int AKeyEvent_getKeyCode(const AInputEvent* e){assert(e->type==1);return e->code;}
bool AInputQueue_preDispatchEvent(AInputQueue*,AInputEvent* e){
    ++e->preCalls;
    assert(!e->finished);
    if(e->pre){e->finished++;return true;}
    return false;
}
void AInputQueue_finishEvent(AInputQueue*,AInputEvent* e,int handled){
    assert(!e->finished);e->finished++;e->handled=handled;
}
#include "gamepad-input.h"
int standard(android_app*,AInputEvent *e){++e->callbacks;return 0;}
int main(){
    for(int key=19;key<=22;++key){
        AInputQueue q{};
        android_app a{&q,standard};
        auto &e=q.events[0];e.code=key;
        gamepad_input::dispatch(&a,[](AInputEvent *d){++d->direct;return true;});
        assert(e.direct==1&&!e.preCalls&&e.finished==1&&e.handled==1);
    }
    for(int test=0;test<6;++test){
        AInputQueue q{};android_app a{&q,standard};
        auto& e=q.events[0];
        if(test==0)e.type=AINPUT_EVENT_TYPE_MOTION;
        if(test==1)e.source=AINPUT_SOURCE_KEYBOARD;
        if(test==2)e.code=AKEYCODE_DPAD_CENTER;
        if(test==3)e.code=AKEYCODE_BUTTON_MODE;
        if(test==4)a.activityState=APP_CMD_PAUSE;
        gamepad_input::dispatch(&a,[](AInputEvent *d){++d->direct;return false;});
        assert(e.finished==1&&!e.handled&&e.preCalls==1&&!e.callbacks);
        assert(e.direct==(test==5));
    }
    {
        AInputQueue q{};android_app a{&q,standard};q.count=2;
        q.events[1].pre=false;
        gamepad_input::dispatch(&a,[](AInputEvent*){return false;});
        assert(q.events[0].finished==1&&!q.events[0].callbacks);
        assert(q.events[1].finished==1&&q.events[1].callbacks==1);
    }
    {
        AInputQueue q{};q.count=2;android_app a{&q,standard};
        gamepad_input::dispatch(&a,[&](AInputEvent*){a.destroyRequested=true;return true;});
        assert(q.events[0].finished==1&&q.events[1].finished==0&&q.cursor==1);
        gamepad_input::dispatch(&a,[](AInputEvent*){return true;});
        assert(q.cursor==1);
    }
    {
        AInputQueue q{},replacement{};q.count=2;android_app a{&q,standard};
        gamepad_input::dispatch(&a,[&](AInputEvent*){a.inputQueue=&replacement;return true;});
        assert(q.events[0].finished==1&&q.cursor==1&&!replacement.cursor);
        a.inputQueue=nullptr;
        gamepad_input::dispatch(&a,[](AInputEvent*){return true;});
    }
    puts("Gamepad source filtering, IME ownership, queue lifetime and exit passed");
}
