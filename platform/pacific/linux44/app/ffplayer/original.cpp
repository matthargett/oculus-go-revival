// SPDX-License-Identifier: GPL-2.0-only
// Local Pacific lab player. The decoder consumes the original MP4 unchanged.
#include <jni.h>
#include <android/native_window_jni.h>
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <algorithm>
#include <time.h>
#include <unistd.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

static int64_t micros(){
    timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    return now.tv_sec*1000000LL+now.tv_nsec/1000;
}

struct App {
    JNIEnv *env;
    jobject owner;
    jmethodID logger,clock,begin,write;
    void log(const char *fmt,...){
        char message[512];
        va_list ap;
        va_start(ap,fmt);
        vsnprintf(message,sizeof(message),fmt,ap);
        va_end(ap);
        jstring s=env->NewStringUTF(message);
        env->CallVoidMethod(owner,logger,s);
        env->DeleteLocalRef(s);
    }
};

struct Preview {
    EGLDisplay d=EGL_NO_DISPLAY;
    EGLSurface s=EGL_NO_SURFACE;
    EGLContext c=EGL_NO_CONTEXT;
    ANativeWindow *w=nullptr;
    GLuint tex[3]={};
    ~Preview(){
        if(d!=EGL_NO_DISPLAY){
            eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
            if(c!=EGL_NO_CONTEXT)eglDestroyContext(d,c);
            if(s!=EGL_NO_SURFACE)eglDestroySurface(d,s);
            eglTerminate(d);
            eglReleaseThread();
        }
        if(w)ANativeWindow_release(w);
    }
    static bool attach(GLuint program,GLenum type,const char *source){
        GLuint shader=glCreateShader(type);
        glShaderSource(shader,1,&source,nullptr);
        glCompileShader(shader);
        GLint ok=0;
        glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        glAttachShader(program,shader);
        glDeleteShader(shader);
        return ok;
    }
    bool open(JNIEnv *env,jobject surface,App& app){
        w=ANativeWindow_fromSurface(env,surface);
        if(!w)return false;
        d=eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if(d==EGL_NO_DISPLAY||!eglInitialize(d,nullptr,nullptr))return false;
        EGLint attrs[]={EGL_SURFACE_TYPE,EGL_WINDOW_BIT,EGL_RENDERABLE_TYPE,0x40,
            EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_NONE};
        EGLConfig cfg;
        EGLint count=0;
        if(!eglChooseConfig(d,attrs,&cfg,1,&count)||!count)return false;
        EGLint options[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        c=eglCreateContext(d,cfg,EGL_NO_CONTEXT,options);
        s=eglCreateWindowSurface(d,cfg,w,nullptr);
        if(c==EGL_NO_CONTEXT||s==EGL_NO_SURFACE||!eglMakeCurrent(d,s,s,c))return false;
        GLint max=0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max);
        app.log("GPU maxTexture=%d %s",max,(const char*)glGetString(GL_RENDERER));
        if(max<4300)return false;
        GLuint p=glCreateProgram();
        if(!attach(p,GL_VERTEX_SHADER,
            "#version 300 es\nout vec2 uv; void main(){vec2 q=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
            "gl_Position=vec4(q*2.-1.,0.,1.);uv=vec2(q.x,1.-q.y);}")||
           !attach(p,GL_FRAGMENT_SHADER,
            "#version 300 es\nprecision highp float;in vec2 uv;out vec4 color;"
            "uniform sampler2D yTex,uTex,vTex;"
            "void main(){vec2 st=vec2(fract(uv.x*2.),(uv.y+step(.5,uv.x))*.5);"
            "float y=(texture(yTex,st).r-16./255.)*1.164384;"
            "float u=texture(uTex,st).r-128./255.;float v=texture(vTex,st).r-128./255.;"
            "color=vec4(y+1.792741*v,y-.213249*u-.532909*v,y+2.112402*u,1.);}"))return false;
        glLinkProgram(p);
        GLint ok=0;
        glGetProgramiv(p,GL_LINK_STATUS,&ok);
        if(!ok)return false;
        glUseProgram(p);
        glGenTextures(3,tex);
        const char *names[]={"yTex","uTex","vTex"};
        glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        for(int i=0;i<3;i++){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(GL_TEXTURE_2D,tex[i]);
            glUniform1i(glGetUniformLocation(p,names[i]),i);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexStorage2D(GL_TEXTURE_2D,1,GL_R8,i?2150:4300,i?2150:4300);
        }
        glViewport(0,0,ANativeWindow_getWidth(w),ANativeWindow_getHeight(w));
        return glGetError()==GL_NO_ERROR;
    }
    bool show(const AVFrame *f){
        if(f->format!=AV_PIX_FMT_YUV420P||f->width!=4300||f->height!=4300)return false;
        for(int i=0;i<3;i++){
            glActiveTexture(GL_TEXTURE0+i);
            glPixelStorei(GL_UNPACK_ROW_LENGTH,f->linesize[i]);
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,i?2150:4300,i?2150:4300,GL_RED,GL_UNSIGNED_BYTE,f->data[i]);
        }
        glDrawArrays(GL_TRIANGLES,0,3);
        return glGetError()==GL_NO_ERROR&&eglSwapBuffers(d,s);
    }
};

struct Decoder {
    AVFormatContext *file=nullptr;
    AVCodecContext *codec=nullptr;
    AVPacket *packet=av_packet_alloc();
    AVFrame *frame=av_frame_alloc();
    int id=-1;
    ~Decoder(){
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
        avformat_close_input(&file);
    }
    int open(bool video){
        int rc=avformat_open_input(&file,"/data/local/tmp/apks/everest.mp4",nullptr,nullptr);
        if(rc<0)return rc;
        const AVCodec *implementation=nullptr;
        id=av_find_best_stream(file,video?AVMEDIA_TYPE_VIDEO:AVMEDIA_TYPE_AUDIO,-1,-1,&implementation,0);
        if(id<0)return id;
        codec=avcodec_alloc_context3(implementation);
        if(!codec||!packet||!frame)return AVERROR(ENOMEM);
        rc=avcodec_parameters_to_context(codec,file->streams[id]->codecpar);
        if(rc<0)return rc;
        if(video&&(codec->width!=4300||codec->height!=4300))return AVERROR(EINVAL);
        codec->thread_count=video?3:1;
        codec->thread_type=FF_THREAD_FRAME;
        codec->max_pixels=4352LL*4352;
        return avcodec_open2(codec,implementation,nullptr);
    }
    int receive(){
        int ret;
        while((ret=avcodec_receive_frame(codec,frame))==AVERROR(EAGAIN)){
            do{
                av_packet_unref(packet);
                ret=av_read_frame(file,packet);
            }while(ret>=0&&packet->stream_index!=id);
            if(ret<0&&ret!=AVERROR_EOF)return ret;
            ret=avcodec_send_packet(codec,ret<0?nullptr:packet);
            if(ret<0)return ret;
        }
        return ret;
    }
};

extern "C" JNIEXPORT void JNICALL Java_org_gorevival_originalcpu_Main_play(JNIEnv *env,jobject obj,
        jobject surface,jboolean video,jint duration){
    jclass cls=env->GetObjectClass(obj);
    App app={env,obj,env->GetMethodID(cls,"log","(Ljava/lang/String;)V"),
        env->GetMethodID(cls,"clock","()I"),env->GetMethodID(cls,"begin","()V"),
        env->GetMethodID(cls,"write","([SI)I")};
    const char *label=video?"video":"audio";
    int64_t opened=micros();
    Decoder d;
    int rc=d.open(video);
    if(rc<0){app.log("FAIL %s open=%d",label,rc);return;}
    app.log("begin %s %s width=%d height=%d rate=%d threads=%d",label,d.codec->codec->name,
        d.codec->width,d.codec->height,d.codec->sample_rate,d.codec->thread_count);
    Preview preview;
    if(video&&!preview.open(env,surface,app)){
        app.log("FAIL EGL gl=%d egl=%d",glGetError(),eglGetError());return;
    }
    int frames=0,presented=0,skipped=0,samples=0,peak=0;
    int64_t start=0,decode=0,render=0,next=1000000,lag=0;
    while(micros()-opened<(duration+5)*1000000LL){
        int64_t t=micros();
        rc=d.receive();
        decode+=micros()-t;
        if(rc<0)break;
        AVFrame *f=d.frame;
        auto pts=av_rescale_q(f->best_effort_timestamp,d.file->streams[d.id]->time_base,AVRational{1,1000000});
        if(frames==0){
            start=micros();
            app.log("first %s pts=%lld startup_ms=%.1f",label,(long long)pts,(start-opened)/1e3);
        }
        ++frames;
        if(micros()-start>=duration*1000000LL)break;
        if(video){
            int head=env->CallIntMethod(obj,app.clock);
            if(env->ExceptionCheck())return;
            if(head<0)break;
            int64_t audio=(int64_t)head*1000000/48000;
            if(frames>1&&pts>audio)usleep(std::min<int64_t>(pts-audio,35000));
            lag=audio-pts;
            if(lag>100000)d.codec->skip_frame=AVDISCARD_NONREF;
            else if(lag<20000)d.codec->skip_frame=AVDISCARD_DEFAULT;
            if(lag>90000&&frames%4!=0){++skipped;continue;}
            t=micros();
            if(!preview.show(f)){
                app.log("FAIL upload format=%d gl=%d egl=%d",f->format,glGetError(),eglGetError());return;
            }
            render+=micros()-t;
            ++presented;
            if(frames==1)env->CallVoidMethod(obj,app.begin);
            if(micros()-start>=next){
                app.log("progress ms=%lld decoded=%d swaps=%d lag_us=%lld",
                    (long long)((micros()-start)/1000),frames,presented,(long long)lag);
                next+=1000000;
            }
        }else{
            if(f->format!=AV_SAMPLE_FMT_FLTP||f->nb_samples>2048||f->ch_layout.nb_channels!=2||
                    f->sample_rate!=48000){app.log("FAIL audio format");return;}
            short pcm[4096];
            for(int i=0;i<f->nb_samples;++i)for(int c=0;c<2;c++){
                int value=std::clamp((int)lrintf(((float*)f->data[c])[i]*32768.f),-32768,32767);
                peak=std::max(peak,std::abs(value));
                pcm[2*i+c]=(short)value;
            }
            jshortArray buffer=env->NewShortArray(2*f->nb_samples);
            if(!buffer)return;
            env->SetShortArrayRegion(buffer,0,2*f->nb_samples,pcm);
            int wrote=env->CallIntMethod(obj,app.write,buffer,2*f->nb_samples);
            env->DeleteLocalRef(buffer);
            if(env->ExceptionCheck())return;
            if(wrote<0)break;
            samples+=wrote/2;
        }
    }
    app.log("RESULT %s elapsed_ms=%.1f decoded=%d swaps=%d skipped=%d decode_ms=%.1f render_ms=%.1f samples=%d peak=%d rc=%d",
        label,start?(micros()-start)/1e3:0.,frames,presented,skipped,decode/1e3,render/1e3,samples,peak,rc);
}
