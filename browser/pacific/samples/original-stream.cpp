// SPDX-License-Identifier: BSD-3-Clause
// Optional loopback transport for the two pinned AVC/AAC WebXR inputs.
#include <jni.h>
#include "box-neon.h"
#include "packet.h"
#ifdef __ANDROID__
#include <android/log.h>
#define CLIP_DIR "/data/local/tmp/apks/"
#else
#include <cstdio>
#define __android_log_print(x,y,...) (fprintf(stderr,__VA_ARGS__),fputc('\n',stderr))
#define CLIP_DIR "./"
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <time.h>
#include <unistd.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace {
constexpr int maxBytes=1440*1440*3/2;
constexpr int64_t done=INT64_MAX;
int64_t now(){
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000000LL+ts.tv_nsec/1000;
}

// Independent demux cursors bound the reorder queue to a single pending
// video frame and audio packet. Both inputs are regular files in this lab.
struct Track {
    AVFormatContext *file=nullptr;
    AVCodecContext *codec=nullptr;
    AVPacket *packet=av_packet_alloc();
    AVFrame *frame=av_frame_alloc();
    int id=-1,skipLength=0,dropped=0;
    int64_t pts=done;
    ~Track(){
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
        avformat_close_input(&file);
    }
    bool open(bool sloths,bool video,int threads,bool reference,bool packetFilter=false){
        const char *path=sloths?CLIP_DIR "sloths.mp4":CLIP_DIR "everest.mp4";
        if(!frame||!packet||avformat_open_input(&file,path,av_find_input_format("mov"),nullptr)<0)return false;
        const AVCodec *implementation=nullptr;
        id=av_find_best_stream(file,video?AVMEDIA_TYPE_VIDEO:AVMEDIA_TYPE_AUDIO,-1,-1,&implementation,0);
        if(id<0||!implementation||implementation->id!=(video?AV_CODEC_ID_H264:AV_CODEC_ID_AAC))return false;
        codec=avcodec_alloc_context3(implementation);
        if(!codec||avcodec_parameters_to_context(codec,file->streams[id]->codecpar)<0)return false;
        if(video&&(codec->width!=(sloths?3840:4300)||codec->height!=(sloths?1920:4300)))return false;
        codec->thread_count=video?threads:1;
        if(video&&reference){
            codec->skip_frame=AVDISCARD_NONREF;
            // With the pinned Everest bitstream, post-dispatch skip alone
            // leaves two of four frame workers handling mostly empty jobs.
            if(packetFilter && !sloths && codec->extradata_size>=5 && codec->extradata[0]==1)
                skipLength=1+(codec->extradata[4]&3);
        }
        codec->thread_type=FF_THREAD_FRAME;
        codec->max_pixels=4352LL*4352;
        return avcodec_open2(codec,implementation,nullptr)>=0;
    }
    bool next(int64_t limit){
        for(;;){
            int rc=avcodec_receive_frame(codec,frame);
            if(rc==AVERROR_EOF){pts=done;return true;}
            if(rc==AVERROR(EAGAIN)){
                do{
                    av_packet_unref(packet);
                    rc=av_read_frame(file,packet);
                }while(rc>=0&&packet->stream_index!=id);
                if(rc<0&&rc!=AVERROR_EOF)return false;
                if(rc>=0 && skipLength && !packet->side_data_elems &&
                   disposable(packet->data,packet->size,skipLength)){
                    ++dropped;
                    continue;
                }
                if(avcodec_send_packet(codec,rc<0?nullptr:packet)<0)return false;
                continue;
            }
            if(rc<0||frame->best_effort_timestamp==AV_NOPTS_VALUE)return false;
            pts=av_rescale_q(frame->best_effort_timestamp,file->streams[id]->time_base,AVRational{1,1000000});
            if(pts<0)continue;
            if(pts>=limit)pts=done;
            return true;
        }
    }
};

struct Scale {
    bool verified=false;
    int convert(const AVFrame *frame,bool sloths,bool compact,uint8_t *output){
        const int w=compact?(sloths?1280:1080):(sloths?1536:1440);
        const int h=sloths?w/2:w;
        if(frame->format!=AV_PIX_FMT_YUV420P||frame->width!=(sloths?3840:4300)||
           frame->height!=(sloths?1920:4300))return 0;
        for(int i=0;i<3;++i){
            int d=i?2:1;
            box::resize<true>(frame->data[i],frame->linesize[i],frame->width/d,frame->height/d,output,w/d,h/d);
            if(!verified){
                size_t n=w*h/(d*d);
                std::unique_ptr<uint8_t[]> ref(new(std::nothrow) uint8_t[n]);
                if(!ref)return 0;
                box::resize<false>(frame->data[i],frame->linesize[i],frame->width/d,frame->height/d,ref.get(),w/d,h/d);
                if(memcmp(ref.get(),output,n)!=0)return 0;
            }
            output+=w*h/(d*d);
        }
        if(!verified)__android_log_print(ANDROID_LOG_INFO,"PacificFrames","box scalar match %dx%d",w,h);
        verified=true;
        return w*h*3/2;
    }
};

struct Sender {
    JNIEnv *env;
    jobject sink;
    jbyteArray bytes;
    jmethodID write;
    // ARM64 little-endian, 16-byte header with no padding.
    bool send(uint32_t type,int64_t pts,const void *data,uint32_t count){
        struct Header {uint32_t type,count;int64_t pts;} header={type,count,pts};
        static_assert(sizeof(Header)==16);
        if(count>maxBytes)return false;
        env->SetByteArrayRegion(bytes,0,sizeof(header),reinterpret_cast<const jbyte*>(&header));
        env->SetByteArrayRegion(bytes,sizeof(header),count,reinterpret_cast<const jbyte*>(data));
        env->CallVoidMethod(sink,write,bytes,0,static_cast<jint>(count+sizeof(header)));
        return !env->ExceptionCheck();
    }
    int fail(const char *message){
        if(!env->ExceptionCheck())send(3,0,message,strlen(message));
        return -1;
    }
};

bool sendAudio(Sender &tx, Track &audio){
    auto *f=audio.frame;
    if(f->format!=AV_SAMPLE_FMT_FLTP||f->nb_samples<1||f->nb_samples>2048||
        f->sample_rate!=48000||f->ch_layout.nb_channels!=2){tx.fail("unexpected AAC format");return false;}
    int16_t pcm[4096];
    for(int i=0;i<f->nb_samples;++i)for(int c=0;c<2;++c){
        float value=reinterpret_cast<float*>(f->data[c])[i];
        pcm[2*i+c]=static_cast<int16_t>(lrintf(std::clamp(value,-1.0f,1.0f)*32767.0f));
    }
    return tx.send(1,audio.pts,pcm,f->nb_samples*4);
}
} // namespace

// A separate AAC cursor lets the device clock keep running during video stalls.
extern "C" JNIEXPORT jint JNICALL Java_org_gorevival_websamples_NativeAudio_feed(
        JNIEnv *env,jobject,jboolean sloths,jlong cutoffMs,jobject output){
    Sender tx{env,output,env->NewByteArray(2048*4+16),
              env->GetMethodID(env->GetObjectClass(output),"write","([BII)V")};
    if(!tx.bytes||!tx.write)return -1;
    Track audio;
    if(!audio.open(sloths,false,1,false))return -1;
    int packets=0;
    while(audio.next(cutoffMs*1000)){
        if(audio.pts==done)return packets;
        if(!sendAudio(tx,audio))return -1;
        ++packets;
    }
    return -1;
}

extern "C" JNIEXPORT jint JNICALL Java_org_gorevival_websamples_SampleServer_stream(
        JNIEnv *env,jobject,jobject output,jboolean sloths,jlong cutoffMs,jint threads,jboolean reference,jboolean packetFilter,jboolean compact){
    const int capacity=compact?1080*1080*3/2:maxBytes;
    Sender tx{env,output,env->NewByteArray(capacity+16),
              env->GetMethodID(env->GetObjectClass(output),"write","([BII)V")};
    if(!tx.bytes||!tx.write)return -1;
    Track audio,video;
    Scale scale;
    std::unique_ptr<uint8_t[]> yuv(new(std::nothrow) uint8_t[capacity+AV_INPUT_BUFFER_PADDING_SIZE]);
    const int64_t limit=cutoffMs*1000;
    if(!yuv||threads<1||threads>4||!audio.open(sloths,false,1,false)||!video.open(sloths,true,threads,reference,packetFilter))return tx.fail("AVC/AAC open failed");
    if(!video.next(limit)||!audio.next(limit)||video.pts==done||audio.pts==done)
        return tx.fail("missing AVC/AAC frame");
    __android_log_print(ANDROID_LOG_INFO,"PacificFrames","threads=%d reference=%d filter=%d",video.codec->thread_count,reference,video.skipLength);
    int videos=0,audios=0,received=0;
    int64_t nextVideo=0,start=now(),notice=start+1000000,scaleUs=0,sendUs=0;
    while(video.pts!=done||audio.pts!=done){
        const bool picture=video.pts<=audio.pts;
        Track &t=picture?video:audio;
        auto *f=t.frame;
        int64_t early=t.pts-(now()-start);
        // Limit bursts while permitting 200 ms of browser preroll.
        if(early>200000)usleep(std::min<int64_t>(early-200000,50000));
        if(picture){
            ++received;
            if(video.pts>=nextVideo){
                int64_t then=now();
                const int n=scale.convert(f,sloths,compact,yuv.get());
                scaleUs+=now()-then;
                if(!n)return tx.fail("unexpected AVC output or scaling failure");
                then=now();
                if(!tx.send(2,video.pts,yuv.get(),n))return -1;
                sendUs+=now()-then;
                ++videos;
                nextVideo=(video.pts*24/1000000+1)*1000000/24;
            }
        }else{
            if(!sendAudio(tx,audio))return -1;
            ++audios;
        }
        if(now()>=notice){
            __android_log_print(ANDROID_LOG_INFO,"PacificFrames",
                "source=%s wall_ms=%lld pts_ms=%lld decoded=%d sent=%d audio=%d scale_us=%lld write_us=%lld filtered=%d",
                sloths?"sloths":"everest",(long long)((now()-start)/1000),(long long)(t.pts/1000),
                received,videos,audios,(long long)scaleUs,(long long)sendUs,video.dropped);
            notice=now()+1000000;
        }
        if(!t.next(limit))return tx.fail("AVC/AAC decode failure");
    }
    return videos;
}
