// SPDX-License-Identifier: GPL-3.0-only
// Opt-in compositor for the single-threaded Prism clients.
#pragma once
#include "build/lens.h"
#include "build/warp.h"
#include <pthread.h>
#include <errno.h>
#include "loss.h"
#ifdef PACIFIC_FRAME_HISTORY
#include "frame-history.h"
#endif
#include "pacific-grid.h"
#if PACIFIC_WARP_SLACK
#include "warp-slack.h"
#endif
#if PACIFIC_WARP_HANDOFF
#include "warp-handoff.h"
#if PACIFIC_WARP_SPLIT
#include "warp-split.h"
#endif
#endif
#if PACIFIC_GRID_ANCHOR
#include "panel-clock.h"
#endif
#if PACIFIC_ORDERED
namespace wsi {
bool composeOrdered(ANativeWindow*,const HxComposeView*,const PacificLayers&,uint64_t);
void resetOrdered();
}
#endif
namespace warp {
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;
static bool started,closing,failed;
static unsigned queueOwners;
#if PACIFIC_WARP_HANDOFF
static WarpHandoff handoff;
#endif
static HxComposeView latest[2];
static uint64_t source;
#if PACIFIC_ORDERED
#include "ordered.h"
#endif
static bool grid;
#if PACIFIC_WARP_SPLIT
static WarpLoan loan;
static HxSessionGfx *owner;
// Only the single producer that owns this queue may call here, with
// both eyes acquired and no Vulkan API calls in progress on its thread.
XrResult yieldQueue(HxSessionGfx *s) {
#if PACIFIC_SPLIT_SPACING
    const auto submitted=hxp::nowNs();
#endif
    pthread_mutex_lock(&lock);
    XrResult result=XR_TIMEOUT_EXPIRED;
    const auto ticket=__atomic_load_n(&handoff.due,__ATOMIC_ACQUIRE);
    const auto limit=loan.limit(hxp::nowNs(),ticket);
    if(started && owner==s && grid && !closing && !failed && queueOwners==2 &&
       latest[0].swapchain && latest[1].swapchain && !loan.offered && limit) {
        const timespec ts{time_t(limit/1000000000),long(limit%1000000000)};
        loan.offered=true;
        loan.posted=false;
        while(loan.offered && !failed && !closing) {
            if(pthread_cond_clockwait(&handoff.posted,&lock,CLOCK_MONOTONIC,&ts))break;
        }
        // A timed-out waiter can race with a successful submit. The
        // result under the lock decides, never the condition return.
        loan.offered=false;
        if(loan.posted){++loan.granted;result=XR_SUCCESS;}
        else ++loan.timeouts;
    } else ++loan.skipped;
    if(failed || closing)result=XR_ERROR_RUNTIME_FAILURE;
#if PACIFIC_SPLIT_SPACING
    pacific_grid::markScene(result==XR_SUCCESS?submitted:0);
#endif
    pthread_mutex_unlock(&lock);
    return result;
}
static bool freeQueue(){return loan.available(queueOwners);}
#else
static bool freeQueue(){return !queueOwners;}
#endif
#ifdef PACIFIC_FRAME_HISTORY
static int64_t published,lateNs;
#if PACIFIC_WARP_PACKET
// Emit six timestamps together after posting. XR_HISTORY trails by six,
// so an unfinished final group has no corresponding history rows.
struct PacketLog {
    long long stamp[6][3]{};
    unsigned count{};
    void add(uint64_t id,int64_t sample,int64_t gyro) {
        auto &s=stamp[count++];
        s[0]=static_cast<long long>(id);
        s[1]=sample;
        s[2]=gyro;
        if(count==6) {
            LOG("XR_PACKET %lld %lld %lld %lld %lld %lld %lld %lld %lld "
                "%lld %lld %lld %lld %lld %lld %lld %lld %lld",
                stamp[0][0],stamp[0][1],stamp[0][2],stamp[1][0],stamp[1][1],stamp[1][2],
                stamp[2][0],stamp[2][1],stamp[2][2],stamp[3][0],stamp[3][1],stamp[3][2],
                stamp[4][0],stamp[4][1],stamp[4][2],stamp[5][0],stamp[5][1],stamp[5][2]);
            count=0;
        }
    }
};
#endif
#endif
static GLsync produced;
static XrQuaternionf delta[2];
static int64_t period=13888889;
static bool fadeOnLoss;
static Visibility visibility;
float gain() {return visibility.gain;}
static unsigned tracked,waiting;
static int64_t worstGate,worstEye;
// Do not immediately take the lock back after a slow present when the
// application has been waiting to acquire the queue or publish a pair.
static void producerLock() {
    int64_t before=hxp::nowNs();
    __atomic_add_fetch(&waiting,1u,__ATOMIC_RELAXED);
    pthread_mutex_lock(&lock);
    __atomic_sub_fetch(&waiting,1u,__ATOMIC_RELAXED);
    auto delay=hxp::nowNs()-before;
    if(delay>worstGate)worstGate=delay;
}
static float maxAngle;
// The projection layer carries the render pose in stage coordinates. Sample
// once for the stereo pair, as late as possible after waiting for the window.
void late(const HxComposeView *views) {
    XrQuaternionf pose;
    motion::sample(0,&pose);
#ifdef PACIFIC_FRAME_HISTORY
    lateNs=hxp::nowNs();
#endif
    visibility.update(hxp::nowNs(),motion::measured,fadeOnLoss);
    tracked+=motion::measured;
    for(int i=0;i<2;++i) {
        // A stale stream holds the last valid pose, including when the app
        // has missed a frame since the last successful late update.
        delta[i]=hx::qnorm(hx::qmul(hx::qconj(views[i].pose.orientation),pose));
        auto &q=delta[i];
        float angle=114.59156f*atan2f(sqrtf(q.x*q.x+q.y*q.y+q.z*q.z),fabsf(q.w));
        if(angle>maxAngle) maxAngle=angle;
    }
}
XrQuaternionf rotation(int eye) {return delta[eye];}
struct GL {
#if PACIFIC_ORDERED
    OrderedGL composer;
#endif
    EGLContext ctx;
    GLuint vao,buf[2],program;
    GLint uv,q,light;
#if PACIFIC_DIRECT_GL
    GLint straight;
#endif
#if PACIFIC_GL_SRGB
    GLint encode,windowEncoding;
#endif
#if PACIFIC_GL_SRGB_AUDIT
    bool colorChecked;
    bool checkColors() {
        // Only enabled in a supervised diagnostic. The shared warp
        // context owns its default pack state and has no PBO bound.
        GLuint fb=0;
        glGenFramebuffers(1,&fb);
        if(!fb)return false;
        bool ok=true;
        for(int eye=0;eye<2 && ok;++eye) {
            const auto &v=latest[eye];
            const auto *sc=v.swapchain;
            GLubyte src[4]{},out[4]{};
            glBindFramebuffer(GL_READ_FRAMEBUFFER,fb);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,
                                   sc->textures[v.imageIndex],0);
            if(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
                ok=false;
                break;
            }
            GLint encoding=0;
            glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING,&encoding);
            glReadPixels(sc->width/4,sc->height/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,src);
            glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
            const int x=width<height?width/2:width*(1+4*eye)/8;
            const int y=width<height?height*(7-4*eye)/8:height/2;
            glReadPixels(x,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,out);
            LOG("XR_GL_COLOR eye=%d encoding=%#x source=%u,%u,%u,%u window=%u,%u,%u,%u",
                eye,encoding,src[0],src[1],src[2],src[3],out[0],out[1],out[2],out[3]);
            ok=encoding==(sc->srgb?GL_SRGB:GL_LINEAR) && glGetError()==GL_NO_ERROR;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER,0);
        glDeleteFramebuffers(1,&fb);
        return ok;
    }
#endif
    int width,height;
    bool init(HxSessionGfx *s) {
        EGLint attr[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        ctx=eglCreateContext(s->display,s->config,s->context,attr);
        if(!ctx) return false;
        if(!s->surface) s->surface=eglCreateWindowSurface(s->display,s->config,s->window,nullptr);
        if(!s->surface || !eglMakeCurrent(s->display,s->surface,s->surface,ctx))return false;
        LOG("XR_WSI EGL asynchronous=%d",eglSwapInterval(s->display,0));
        eglQuerySurface(s->display,s->surface,EGL_WIDTH,&width);
        eglQuerySurface(s->display,s->surface,EGL_HEIGHT,&height);
        LOG("GL window %dx%d, rotation=%d shared warp",width,height,width<height?90:0);
        program=glCreateProgram();
        const char *src[]={optics::vs,optics::fs};
        for(int i=0;i<2;i++) {
            GLuint sh=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);
            glShaderSource(sh,1,&src[i],nullptr);glCompileShader(sh);
            GLint ok=0;
            glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
            if(!ok) {
                char log[512]={};
                glGetShaderInfoLog(sh,sizeof(log),nullptr,log);
                ERR("warp shader %s",log);glDeleteShader(sh);return false;
            }
            glAttachShader(program,sh);glDeleteShader(sh);
        }
        glLinkProgram(program);
        GLint linked=0;
        glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked) {
            char log[512]={};
            glGetProgramInfoLog(program,sizeof(log),nullptr,log);
            ERR("warp GLSL %s",log);return false;
        }
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program,"src"),0);
        glUniform1i(glGetUniformLocation(program,"turn"),width<height);
#if PACIFIC_GL_SRGB
        encode=glGetUniformLocation(program,"encode");
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_BACK,
            GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING,&windowEncoding);
        if(encode<0 || (windowEncoding!=GL_LINEAR && windowEncoding!=GL_SRGB))return false;
        LOG("XR_GL_WINDOW encoding=%#x",windowEncoding);
#endif
#if PACIFIC_DIRECT_GL
        straight=glGetUniformLocation(program,"straight");
        if(straight<0)return false;
#endif
        light=glGetUniformLocation(program,"gain");
        uv=glGetUniformLocation(program,"uv");q=glGetUniformLocation(program,"q");
        glGenVertexArrays(1,&vao);glBindVertexArray(vao);
        glGenBuffers(2,buf);glBindBuffer(GL_ARRAY_BUFFER,buf[0]);
        glBufferData(GL_ARRAY_BUFFER,sizeof(optics::mesh),optics::mesh,GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,buf[1]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(optics::indices),optics::indices,GL_STATIC_DRAW);
        for(int i=0;i<4;++i)glEnableVertexAttribArray(i);
        glDisable(GL_DITHER);
        return light>=0 && uv>=0 && q>=0 && width && height && glGetError()==GL_NO_ERROR;
    }
#ifdef PACIFIC_WARP_AUDIT
    bool inspected;
#endif
    bool draw() {
        if(produced) {
            glWaitSync(produced,0,GL_TIMEOUT_IGNORED);glDeleteSync(produced);produced=nullptr;
        }
        auto *rendered=latest;
#if PACIFIC_ORDERED
        if(ordered.count) {
            if(!composer.draw())return false;
            rendered=composer.views;
            glUseProgram(program);
            glBindVertexArray(vao);
        }
#endif
        late(rendered);
        glUniform1f(light,gain());
        glClear(GL_COLOR_BUFFER_BIT);
        for(int e=0;e<2;++e) {
            auto &v=rendered[e];auto *sc=v.swapchain;auto &r=v.rect;
            if(width<height)glViewport(0,e?0:height/2,width,e?height/2:height-height/2);
            else glViewport(e?width/2:0,0,e?width-width/2:width/2,height);
            glUniform4fv(q,1,&delta[e].x);
#if PACIFIC_DIRECT_GL
            glUniform1i(straight,!ordered.count && v.blendAlpha && !v.premultiplied);
            if(!ordered.count) {
                float crop[4];
                pacific::directCrop(v,crop);
                glUniform4fv(uv,1,crop);
            } else
#endif
            glUniform4f(uv,float(r.offset.x)/sc->width,float(r.offset.y)/sc->height,
                           float(r.extent.width)/sc->width,float(r.extent.height)/sc->height);
#if PACIFIC_GL_SRGB
            glUniform1i(encode,sc->srgb && windowEncoding==GL_LINEAR);
#endif
            glBindTexture(GL_TEXTURE_2D,sc->textures[v.imageIndex]);
            for(int i=0;i<4;++i)glVertexAttribPointer(i,2,GL_FLOAT,GL_FALSE,sizeof(optics::Vertex),
                (const void*)(sizeof(optics::mesh[0])*e+8*i));
            glDrawElements(GL_TRIANGLES,6144,GL_UNSIGNED_SHORT,nullptr);
        }
#if PACIFIC_GL_SRGB_AUDIT
        if(!colorChecked) {
            if(!checkColors())return false;
            colorChecked=true;
        }
#endif
#ifdef PACIFIC_WARP_AUDIT
        if(!inspected) {
            audit::capture(latest,width,height);
            inspected=true;
        }
#endif
#if PACIFIC_ORDERED
        if(ordered.count) {
            if(!composer.consumed())return false;
        } else
#endif
        for(auto &v:latest) {
            auto &sync=v.swapchain->consumed[v.imageIndex];
            if(sync)glDeleteSync(sync);
            sync=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
            if(!sync)return false;
        }
        glFlush();
        return glGetError()==GL_NO_ERROR;
    }
    void stop(HxSessionGfx *s) {
        if(!ctx)return;
        if(eglGetCurrentContext()==ctx) {
#if PACIFIC_ORDERED
            composer.stop();
#endif
            glFinish();glDeleteBuffers(2,buf);glDeleteVertexArrays(1,&vao);
            if(program)glDeleteProgram(program);
            eglMakeCurrent(s->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        }
        eglDestroyContext(s->display,ctx);
    }
};
static void *run(void *p) {
    pthread_setname_np(pthread_self(),"PrismWarp");
    auto *s=static_cast<HxSessionGfx*>(p);
    GL gl{};
#if PACIFIC_GRID_ANCHOR
    if(grid) {
        int64_t stamp=pacific_grid::firstPresent();
        bool aligned=pacific_grid::anchor(hxp::nowNs(),stamp);
        LOG("XR_PANEL aligned=%d expected_ns=%lld phase_ns=%lld lead_ns=%lld",
            int(aligned),(long long)stamp,(long long)pacific_grid::phaseNs(),(long long)pacific_grid::lead);
    }
#endif
    bool ok=s->vulkan || gl.init(s);
#ifdef PACIFIC_FRAME_HISTORY
#if PACIFIC_WARP_PACKET
    PacketLog packets;
#endif
    frame_history::History history;
    if(ok)history.open(s->window);
#endif
    int64_t begin=hxp::nowNs(),tick=begin,prev=0,worst=0;
    unsigned posts=0,repeats=0,busy=0;
    uint64_t base=0,last=0;
    int64_t maxDequeue=0,maxSubmit=0;
#if PACIFIC_WARP_SLACK
    int64_t firstSlot=0;
    unsigned shifted=0;
#endif
    int64_t lastWarp=0;
    if(grid)pacific_grid::sleepTo(pacific_grid::next(hxp::nowNs(),0,period,0));
    while(ok) {
        int64_t before=hxp::nowNs();
        if(s->vulkan && !wsi::dequeue(s->window)){ok=false;break;}
        int64_t dequeued=hxp::nowNs();
        if(dequeued-before>maxDequeue)maxDequeue=dequeued-before;
        pthread_mutex_lock(&lock);
        if(closing){pthread_mutex_unlock(&lock);break;}
        bool post=latest[0].swapchain && freeQueue() && !__atomic_load_n(&waiting,__ATOMIC_RELAXED);
#if PACIFIC_WARP_SLACK
        const auto slot=firstSlot;
        firstSlot=0; // Never wait twice, including a busy retry.
        if(post && grid && s->vulkan && slot) {
            const auto wake=warp_slack::target(slot,pacific_grid::phaseNs(),period,
                                               hxp::nowNs(),published,last,source);
            if(wake) {
                ++shifted;
                // No image or view pointers survive the unlocked interval.
                pthread_mutex_unlock(&lock);
                pacific_grid::sleepTo(wake);
                pthread_mutex_lock(&lock);
                if(closing){pthread_mutex_unlock(&lock);break;}
                post=latest[0].swapchain && freeQueue() &&
                     !__atomic_load_n(&waiting,__ATOMIC_RELAXED);
            }
        }
#endif
        auto frame=source;
#ifdef PACIFIC_FRAME_HISTORY
        auto info=post?history.begin(frame,published,before):frame_history::History::Frame{};
#endif
        if(grid && post)lastWarp=hxp::nowNs();
#if PACIFIC_ORDERED
        if(post && s->vulkan && ordered.count)
            ok=wsi::composeOrdered(s->window,latest,ordered,frame);
        else
#endif
        if(post)ok=s->vulkan?wsi::compose(s->window,latest):gl.draw();
        else ++busy;
#if PACIFIC_WARP_HANDOFF
#if PACIFIC_WARP_SPLIT
        if(post)loan.finish(ok);
#endif
        if(grid && post && s->vulkan)handoff.complete();
#if PACIFIC_WARP_EARLY
        // A late repeat cannot take the drain path. Publish its successor
        // before unlocking, or a blocked producer may see no ticket at all.
        int64_t armed=0;
        if(grid && post && ok && s->vulkan && last && frame==last) {
            const auto done=hxp::nowNs();
            if(done-lastWarp>=5000000) {
                armed=pacific_grid::next(done,lastWarp,period,0);
                handoff.arm(armed);
            }
        }
#endif
#endif
        if(!ok)failed=true; // block reacquisition after a failed draw or submit
        pthread_mutex_unlock(&lock);
        if(post && ok && !s->vulkan)ok=eglSwapBuffers(s->display,s->surface);
        if(!ok)break;
        int64_t now=hxp::nowNs();
#if PACIFIC_WARP_TICKETS
        if(post && s->vulkan && now-before>=5000000) {
            const auto &t=wsi::presentTimes;
            LOG("XR_PRESENT pair=%llu begin=%lld dequeued=%lld sample=%lld submit=%lld enter=%lld returned=%lld out=%lld",
                (unsigned long long)frame,(long long)before,(long long)dequeued,(long long)lateNs,
                (long long)t.submit,(long long)t.enter,(long long)t.returned,(long long)now);
        }
#endif
        if(post && now-dequeued>maxSubmit)maxSubmit=now-dequeued;
#if PACIFIC_WARP_DRAIN
        bool defer=false;
#endif
        if(post && ok) {
#ifdef PACIFIC_FRAME_HISTORY
            history.record(info,lateNs,now);
#if PACIFIC_WARP_PACKET
            if(info.id)packets.add(info.id,lateNs,motion::measuredGyroNs);
#endif
#endif
            ++posts;
            if(prev && now-prev>worst)worst=now-prev;
            prev=now;
#if PACIFIC_WARP_DRAIN
            // A qualified recovery only defers a predicted repeat.
            if(grid && last && frame==last+1 && history.drain.take(now,lastWarp,
                    pacific_grid::next(now,lastWarp,period,0),info.id)) {
                // The six-swap observer can miss a recent queue contraction.
                // Only a qualified candidate pays for a live check. Retain
                // the cooldown even on veto to avoid querying on each frame.
                frame_history::DrainCheck gate;
                gate.query(history.window,history.perform,history.present,info.id);
                const auto checked=hxp::nowNs();
                defer=gate.allows(lastWarp,now,checked);
                LOG("XR_DRAIN_CHECK pair=%llu rc=%d acquire=%d latch=%d first=%d dequeue=%d elapsed_us=%lld allow=%d",
                    (unsigned long long)frame,gate.rc,gate.state(gate.acquire),gate.state(gate.latch),
                    gate.state(gate.first),gate.state(gate.dequeue),(long long)((checked-now)/1000),defer);
                if(defer)LOG("XR_RECOVER pair=%llu",(unsigned long long)frame);
            }
#endif
            repeats+=last==frame;
            last=frame;
        }
        if(now-begin>=1000000000LL) {
            if(s->vulkan) {
                pthread_mutex_lock(&lock);
                auto gate=worstGate,eye=worstEye;
#if PACIFIC_WARP_HANDOFF
                auto stats=handoff.resetStats();
#if PACIFIC_WARP_SPLIT
                auto report=loan;
                loan.granted=loan.skipped=loan.timeouts=0;
#endif
#endif
                worstGate=worstEye=0;
                pthread_mutex_unlock(&lock);
#if PACIFIC_WARP_HANDOFF
                if(grid)LOG("XR_HANDOFF wait=%u timeout=%u max_us=%lld",
                            stats.waits,stats.timeouts,(long long)(stats.worst/1000));
#endif
#if PACIFIC_WARP_SPLIT
                LOG("XR_LOAN grant=%u skip=%u timeout=%u",report.granted,report.skipped,report.timeouts);
#endif
                LOG("XR_QUEUE gate_us=%lld eye_us=%lld",(long long)(gate/1000),(long long)(eye/1000));
            }
#if PACIFIC_WARP_SLACK
            LOG("XR_SLACK attempts=%u",shifted);
            shifted=0;
#endif
            LOG("XR_COST dequeue_us=%lld submit_us=%lld",(long long)(maxDequeue/1000),(long long)(maxSubmit/1000));
            maxDequeue=maxSubmit=0;
            LOG("XR_WARP api=%s span_ms=%lld submitted=%llu posts=%u repeated=%u tracked=%u busy=%u peak_deg=%.4f max_us=%lld",
                s->vulkan?"VK":"GL",(long long)((now-begin)/1000000),(unsigned long long)(frame-base),
                posts,repeats,tracked,busy,maxAngle,(long long)(worst/1000));
            begin=now;base=frame;posts=repeats=tracked=busy=0;worst=0;maxAngle=0;
        }
        // A busy producer is a short retry, not a shift of the clock.
        if(grid && post) {
            auto next=pacific_grid::next(now,lastWarp,period,0);
#if PACIFIC_WARP_DRAIN
            if(defer)next+=period;
#endif
#if PACIFIC_WARP_HANDOFF
#if PACIFIC_WARP_EARLY
            if(armed)next=armed;
            else
#endif
            if(s->vulkan)handoff.arm(next);
#endif
#if PACIFIC_WARP_SLACK
            firstSlot=next;
#endif
            pacific_grid::sleepTo(next);
            continue;
        }
        if(post)tick+=period;
        if(tick<now-period)tick=now;
        int64_t wake=post?tick:now+250000;
        timespec ts{time_t(wake/1000000000),long(wake%1000000000)};
        while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,nullptr)==EINTR){}
    }
    if(!ok) {
        ERR("XR_WARP failed egl=%#x",eglGetError());
        pthread_mutex_lock(&lock);failed=true;pthread_mutex_unlock(&lock);
    }
    gl.stop(s);
    return nullptr;
}
void stop() {
    if(started) {
        pthread_mutex_lock(&lock);closing=true;pthread_mutex_unlock(&lock);
        pthread_join(thread,nullptr);
#if PACIFIC_GRID_ANCHOR
        pacific_grid::anchor(0,0);
#endif
    }
    if(produced)glDeleteSync(produced);
    visibility={};worstGate=worstEye=0;
#if PACIFIC_WARP_HANDOFF
    handoff.complete();
    handoff.resetStats();
#endif
#if PACIFIC_PUBLISH_GUARD
    pacific_grid::publish(0);
#endif
#if PACIFIC_WARP_SPLIT
    loan={};owner=nullptr;
#if PACIFIC_SPLIT_SPACING
    pacific_grid::markScene(0);
#endif
#endif
#if PACIFIC_ORDERED
    ordered.count=0;
    wsi::resetOrdered();
#endif
    produced=nullptr;source=0;queueOwners=tracked=0;maxAngle=0;
    memset(latest,0,sizeof(latest));started=closing=failed=false;
}
bool publish(HxSessionGfx *s,const HxComposeView *v,float hz,const PacificLayers *layers=nullptr) {
    GLsync done=nullptr;
    if(!s->vulkan) {
        if(eglGetCurrentContext()!=s->context)return false;
        done=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);glFlush();
        if(!done)return false;
    }
    producerLock();
    if(produced)glDeleteSync(produced);
    produced=done;
#if PACIFIC_ORDERED
    ordered.count=layers?layers->count:0;
    if(ordered.count)memcpy(ordered.items,layers->items,ordered.count*sizeof(PacificLayer));
#endif
    ++source;memcpy(latest,v,sizeof(latest));
#ifdef PACIFIC_FRAME_HISTORY
    published=hxp::nowNs();
#if PACIFIC_PUBLISH_GUARD
    pacific_grid::publish(s->vulkan?published:0);
#endif
#endif
    if(!started) {
#if PACIFIC_WARP_SPLIT
        owner=s;
#endif
        grid=pacific_grid::active(hz);
        period=grid?pacific_grid::scan:int64_t(1e9/hz);
        if(grid)LOG("XR_GRID scan_ns=%lld app_offset_us=%lld",(long long)period,(long long)(pacific_grid::offset/1000));
        started=pthread_create(&thread,nullptr,run,s)==0;
    }
    bool ok=started && !failed;
    pthread_mutex_unlock(&lock);
    return ok;
}
// Prism issues Vulkan submissions strictly between acquiring and releasing
// its eyes. Reserve its single VkQueue for this interval. The GL path has
// independent contexts and fences in both directions.
bool transfer(HxSwapchainGfx *sc,uint32_t i,bool acquire,bool vk) {
#if PACIFIC_WARP_TICKETS
    const auto enter=hxp::nowNs();
#endif
    producerLock();
#if PACIFIC_WARP_TICKETS
    const auto locked=hxp::nowNs();
    auto result=WarpHandoff::Skipped;
    const auto pair=source+1;
    const auto due=__atomic_load_n(&handoff.due,__ATOMIC_ACQUIRE);
    const bool trace=acquire && vk && started && grid && !closing && !failed &&
        !queueOwners && latest[0].swapchain && ((due>0 && locked-due>=-3000000 && locked-due<period) || locked-enter>=5000000);
#endif
#if PACIFIC_WARP_HANDOFF
    // The first acquire is the last place to grant the warp worker a
    // turn without revoking the application's exclusive queue access.
    if(acquire && vk && started && grid && !closing && !failed &&
       !queueOwners && latest[0].swapchain)
#if PACIFIC_WARP_TICKETS
        result=handoff.yieldIfDue(&lock,locked-enter);
#else
        handoff.yieldIfDue(&lock);
#endif
#endif
#if PACIFIC_WARP_TICKETS
    const auto out=hxp::nowNs();
#endif
    bool ok=!failed && !closing;
    if(acquire) {
#if PACIFIC_ORDERED
        if(ordered.count)forEachSource([&](HxSwapchainGfx *chain,unsigned image){
            if(sc==chain && i==image)latest[0].swapchain=nullptr;
            return true;
        });
#endif
        for(auto &v:latest)if(v.swapchain==sc && v.imageIndex==i)latest[0].swapchain=nullptr;
        if(vk) {
            int64_t before=hxp::nowNs();
            if(ok && (ok=wsi::acquire(sc,i)))++queueOwners;
            auto elapsed=hxp::nowNs()-before;
            if(elapsed>worstEye)worstEye=elapsed;
        } else if(auto &sync=sc->consumed[i]) {
            glWaitSync(sync,0,GL_TIMEOUT_IGNORED);
            glDeleteSync(sync);sync=nullptr;
        }
    } else if(vk) {
        if(queueOwners)--queueOwners;
        else ok=false;
    }
#if PACIFIC_WARP_TICKETS
    const auto eye=hxp::nowNs();
#endif
    pthread_mutex_unlock(&lock);
#if PACIFIC_WARP_TICKETS
    if(trace)LOG("XR_TICKET pair=%llu enter=%lld locked=%lld due=%lld out=%lld eye=%lld timeout=%d waited=%d",
                 (unsigned long long)pair,(long long)enter,(long long)locked,(long long)due,
                 (long long)out,(long long)eye,result==WarpHandoff::Timeout,result!=WarpHandoff::Skipped);
#endif
    return ok;
}
} // namespace warp
