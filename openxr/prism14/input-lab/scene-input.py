# SPDX-License-Identifier: GPL-2.0-only
"""Instrument a disposable clients/ staging directory for a gamepad probe."""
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
p.write_text(s)
p=Path('scene.glsl')
s=p.read_text()
swap('vec3(.08,1.42,1.14),smoothstep(-1.,2.85,h)', 'vec3(.08,1.42,1.14)+vec3(0.,-.23,.32)*eye[0].w,smoothstep(-1.,2.85,h)')
p.write_text(s)
