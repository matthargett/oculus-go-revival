# SPDX-License-Identifier: GPL-2.0-only
"""Instrument a disposable clients/ staging directory for a gamepad probe."""
import os
from pathlib import Path
p=Path('prism.cpp')
s=p.read_text()
def swap(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
swap('struct App {','''static long long nowInput(){
    timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
struct App {
    android_app *host=nullptr;
    unsigned serial=0,committed=0;
    int key=0,device=0,source=0;
    long long press=0,dispatch=0,sample=0;
    bool inDrain=false,fromDrain=false;
    // Alternating four-key blocks. No cue depends on which path read a key.
    bool useDrain() const {return (committed/4)%2!=0;}''')
swap('#include <string.h>','#include <string.h>\n#include <time.h>')
swap('    android->userData=&app;', '    app.host=android;\n    android->userData=&app;')
swap('        if (!draw(f,indices)) return false;', '''        // Poll only input, on the owning looper thread. This is after both
        // eye acquires and before either submission. Never sample mid-pair.
        if(useDrain() && host->inputQueue && AInputQueue_hasEvents(host->inputQueue)>0){
            inDrain=true;
            host->inputPollSource.process(host,&host->inputPollSource);
            inDrain=false;
        }
        if(serial){
            f.eye[0][3]=(key==AKEYCODE_DPAD_RIGHT||key==AKEYCODE_DPAD_UP)?1.f:-1.f;
            if(serial!=committed)sample=nowInput();
        }
        if (!draw(f,indices)) return false;''')
swap('        if (end.layerCount && ++frames%360==1) {','''        if(end.layerCount && serial!=committed){
            LOG("XR_PAD %u %u %d %d %d %d %d %lld %lld %lld %lld %lld",serial,frames+1,key,device,
                source,int(useDrain()),int(fromDrain),press,dispatch,sample,nowInput(),(long long)end.displayTime);
            committed=serial;
        }
        if (end.layerCount && ++frames%360==1) {''')
swap('    auto key=AKeyEvent_getKeyCode(event);','''    auto key=AKeyEvent_getKeyCode(event);
    if(key==AKEYCODE_DPAD_RIGHT||key==AKEYCODE_DPAD_LEFT||key==AKEYCODE_DPAD_UP||key==AKEYCODE_DPAD_DOWN){
        if(AKeyEvent_getAction(event)==AKEY_EVENT_ACTION_DOWN&&!AKeyEvent_getRepeatCount(event)){
            auto *a=static_cast<App*>(app->userData);
            a->dispatch=nowInput();a->press=AKeyEvent_getEventTime(event);
            a->device=AInputEvent_getDeviceId(event);a->source=AInputEvent_getSource(event);
            a->key=key;a->fromDrain=a->inDrain;
            ++a->serial;
        }
        return 1;
    }''')
trial=os.environ.get('PRISM_INPUT_PATH','poll')
if trial not in ('poll','predispatch'):raise ValueError('Unknown input trial')
if trial=='predispatch':
    # The controlled predispatch trial always drains after image acquisition.
    header=Path(__file__).with_name('gamepad-input.h').read_text()
    Path('gamepad-input.h').write_text(header)
    swap('    bool useDrain() const {return (committed/4)%2!=0;}', '''    bool useDrain() const {return true;}
    bool direct() const {return (committed/4)%2!=0;}
    bool focused=false,directHandled=false,firstLate=false;
    long long firstEvent=0,firstTime=0,locateStart=0,locateDone=0,acquired=0;
    bool ownsInput() const {
        return running && focused && !quit && host && host->activityState==APP_CMD_RESUME &&
               !host->destroyRequested;
    }''')
    swap('        if(useDrain() && host->inputQueue','        acquired=nowInput();\n        if(useDrain() && ownsInput() && host->inputQueue')
    swap('            committed=serial;', '''            LOG("XR_INPUT_PATH %u %d %d %d %lld %lld %lld %lld %lld",serial,
                int(direct()),int(directHandled),int(firstLate),firstEvent,firstTime,
                locateStart,locateDone,acquired);
            committed=serial;''')
    swap('    if(key==AKEYCODE_DPAD_RIGHT||key==AKEYCODE_DPAD_LEFT||key==AKEYCODE_DPAD_UP||key==AKEYCODE_DPAD_DOWN){',
         '    if(gamepad_input::dpad(event) && static_cast<App*>(app->userData)->ownsInput()){')
    swap('#include <android_native_app_glue.h>', '#include <android_native_app_glue.h>\n#include "gamepad-input.h"')
    swap('            LOG("state=%d",state);','''            LOG("state=%d",state);
            focused=state==XR_SESSION_STATE_FOCUSED;''')
    swap('            XR(xrLocateViews(session,&locate,&flags,2,&n,views));','''            locateStart=nowInput();
            XR(xrLocateViews(session,&locate,&flags,2,&n,views));
            locateDone=nowInput();''')
    swap('    android->onInputEvent=prism::input;', '''    android->onInputEvent=prism::input;
    android->inputPollSource.process=[](android_app *host,android_poll_source*){
        auto *a=static_cast<prism::App*>(host->userData);
        gamepad_input::dispatch(host,[host,a](AInputEvent* e) {
            if(!a->ownsInput())return false;
            const bool down=AKeyEvent_getAction(e)==AKEY_EVENT_ACTION_DOWN&&!AKeyEvent_getRepeatCount(e);
            if(down && AKeyEvent_getEventTime(e)!=a->firstEvent){
                a->firstTime=prism::nowInput();
                a->firstEvent=AKeyEvent_getEventTime(e);
                a->firstLate=a->inDrain;
                a->directHandled=false;
            }
            if(!a->direct())return false;
            const bool handled=prism::input(host,e)!=0;
            if(down)a->directHandled=handled;
            return handled;
        });
    };''')
p.write_text(s)
p=Path('scene.glsl')
s=p.read_text()
swap('vec3(.08,1.42,1.14),smoothstep(-1.,2.85,h)', 'vec3(.08,1.42,1.14)+vec3(0.,-.23,.32)*eye[0].w,smoothstep(-1.,2.85,h)')
p.write_text(s)
