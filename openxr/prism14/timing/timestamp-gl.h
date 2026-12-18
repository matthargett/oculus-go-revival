// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <string.h>
#include "measure.h"
namespace prism::measure {
struct Elapsed {
    static constexpr int Ring=8;
    PFNGLGENQUERIESEXTPROC generate;
    PFNGLDELETEQUERIESEXTPROC destroy;
    PFNGLBEGINQUERYEXTPROC begin;
    PFNGLENDQUERYEXTPROC end;
    PFNGLGETQUERYIVEXTPROC bits;
    PFNGLGETQUERYOBJECTUIVEXTPROC available;
    PFNGLGETQUERYOBJECTUI64VEXTPROC value;
    GLuint names[Ring][3];
    bool used[Ring], valid[Ring];
    bool tried, enabled;
    int passes,current;
    bool init(int count) {
        passes=count;
        GLint n=0;
        glGetIntegerv(GL_NUM_EXTENSIONS,&n);
        bool found=false;
        for(int i=0;i<n;++i) {
            const auto ext=(const char*)glGetStringi(GL_EXTENSIONS,i);
            if(ext && !strcmp(ext,"GL_EXT_disjoint_timer_query"))found=true;
        }
        if(!found) return false;
#define LOAD(field,symbol) field=reinterpret_cast<decltype(field)>(eglGetProcAddress(#symbol)); if(!field)return false
        LOAD(generate, glGenQueriesEXT);
        LOAD(destroy, glDeleteQueriesEXT);
        LOAD(begin, glBeginQueryEXT);
        LOAD(end, glEndQueryEXT);
        LOAD(bits, glGetQueryivEXT);
        LOAD(available, glGetQueryObjectuivEXT);
        LOAD(value, glGetQueryObjectui64vEXT);
#undef LOAD
        GLint width=0;
        bits(GL_TIME_ELAPSED_EXT,GL_QUERY_COUNTER_BITS_EXT,&width);
        if(width<30) return false;
        for(auto &set:names)generate(passes,set);
        return true;
    }
    void start(int count) {
        stats.start();
        if(!tried){
            tried=true;
            enabled=init(count);
            LOG("XR_TIMER GL_EXT_disjoint_timer_query enabled=%d passes=%d",enabled,passes);
        }
        current=-1;
        if(!enabled)return;
        GLint disjoint=0;
        glGetIntegerv(GL_GPU_DISJOINT_EXT,&disjoint);
        if(disjoint)for(auto &flag:valid)flag=false;
        int slot=stats.frame%Ring;
        if(used[slot]) {
            for(int i=0;i<passes;i++) {
                GLuint ready=0;
                available(names[slot][i],GL_QUERY_RESULT_AVAILABLE_EXT,&ready);
                if(!ready){++stats.busy;return;}
            }
            GLuint64 duration[3]{};
            if(valid[slot]){
                for(int i=0;i<passes;i++)value(names[slot][i],GL_QUERY_RESULT_EXT,&duration[i]);
                glGetIntegerv(GL_GPU_DISJOINT_EXT,&disjoint);
                if(disjoint)for(auto &flag:valid)flag=false;
            }
            if(!valid[slot])++stats.bad;
            else if(passes==1)stats.sample(-1,-1,-1,duration[0]);
            else stats.sample(duration[0],duration[1],duration[2],double(duration[0])+duration[1]+duration[2]);
        }
        current=slot;
        begin(GL_TIME_ELAPSED_EXT,names[slot][0]);
    }
    void next(int pass) {
        if(current<0)return;
        end(GL_TIME_ELAPSED_EXT);
        begin(GL_TIME_ELAPSED_EXT,names[current][pass]);
    }
    void stop() {
        if(current>=0) {
            end(GL_TIME_ELAPSED_EXT);
            used[current]=valid[current]=true;
        }
        stats.finish();
    }
    void close(){
        if(enabled)for(auto &set:names)destroy(passes,set);
        *this={};
        stats={};
    }
};
static Elapsed timer;
}
