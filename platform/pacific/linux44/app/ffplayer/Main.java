// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.originalcpu;

import android.app.Activity;
import android.media.*;
import android.os.Bundle;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import java.io.*;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

public final class Main extends Activity implements SurfaceHolder.Callback {
    static {System.loadLibrary("original");}
    final StringBuilder report=new StringBuilder();
    final CountDownLatch ready=new CountDownLatch(1);
    volatile AudioTrack track;
    volatile boolean stop;
    boolean started;
    private native void play(Surface surface,boolean video,int seconds);
    private synchronized void log(String value){
        Log.i("PacificCPU",value);
        if(report.length()<30000)report.append(value).append('\n');
    }
    private int write(short[] pcm,int samples){
        if(stop)return -1;
        return track.write(pcm,0,samples);
    }
    private int clock(){
        AudioTrack t=track;
        return stop?-1:t==null?0:t.getPlaybackHeadPosition();
    }
    private void begin(){ready.countDown();}
    public void onCreate(Bundle state){
        super.onCreate(state);
        SurfaceView view=new SurfaceView(this);
        view.getHolder().setFixedSize(1280,720);
        view.getHolder().addCallback(this);
        setContentView(view);
    }
    public void surfaceCreated(SurfaceHolder h){
        if(started)return;
        started=true;
        final int seconds=Math.min(31,Math.max(3,getIntent().getIntExtra("seconds",8)));
        Surface s=h.getSurface();
        new Thread(()->{
            try{
                int size=AudioTrack.getMinBufferSize(48000,AudioFormat.CHANNEL_OUT_STEREO,AudioFormat.ENCODING_PCM_16BIT);
                track=new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(48000).setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                    .setBufferSizeInBytes(Math.max(size*2,16384)).build();
                if(!ready.await(6,TimeUnit.SECONDS))throw new IllegalStateException("video not ready");
                track.play();
                play(null,false,seconds);
                log("audio head="+clock()+" underruns="+track.getUnderrunCount());
            }catch(Exception e){log("audio error "+e);}
        },"Sound").start();
        new Thread(()->{
            try{play(s,true,seconds);}
            catch(Exception e){log("video error "+e);}
            finally{log("DONE video");}
        },"Movie").start();
    }
    public void surfaceChanged(SurfaceHolder h,int f,int w,int height){}
    public void surfaceDestroyed(SurfaceHolder h){stop=true;}
    public void onDestroy(){
        stop=true;
        if(track!=null)track.release();
        super.onDestroy();
    }
    @Override public synchronized void dump(String p,FileDescriptor fd,PrintWriter out,String[] args){
        out.print(report);
    }
}
