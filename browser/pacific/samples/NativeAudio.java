// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import android.media.*;
import android.util.Log;
import java.io.*;
import java.nio.*;

/**
 * Optional lab clock. The decoder thread never holds a video buffer while
 * writing to AudioTrack. Video time is the timestamp of a completed socket
 * write, not an assertion about Chromium's compositor or speaker latency.
 */
final class NativeAudio extends OutputStream {
    static final String TAG="PacificPCM";
    static final int RATE=48000;
    final OutputStream out;
    final Thread sound;
    volatile long videoUs=-1;
    volatile long headUs;
    volatile boolean stopped,failed,started;
    private native int feed(boolean sloths,long limitMs,OutputStream pcm) throws IOException;

    NativeAudio(OutputStream output,boolean sloths,long limitMs){
        out=output;
        sound=new Thread(()->play(sloths,limitMs),"PacificAAC");
        sound.start(); // Fill PCM concurrently with first picture decoding.
    }

    public void write(int n)throws IOException{throw new IOException("whole packets required");}
    public void write(byte[] packet,int offset,int len)throws IOException{
        if(failed)throw new IOException("AudioTrack stopped");
        ByteBuffer b=ByteBuffer.wrap(packet,offset,len).order(ByteOrder.LITTLE_ENDIAN);
        int kind=b.getInt();
        if(b.getInt()!=len-16)throw new IOException("invalid packet");
        long pts=b.getLong();
        // Hold the first picture until hardware playback actually advances.
        if(kind==2 && started && headUs==0){
            long start=System.nanoTime();
            while(headUs==0 && !failed && System.nanoTime()-start<8000000000L)sleep(5);
            Log.i(TAG,"first_head_wait_ms="+(System.nanoTime()-start)/1000000+" head_ms="+headUs/1000);
            if(headUs==0||failed)throw new IOException("AudioTrack did not advance");
        }
        // Never send a burst of future frames when a slow video decode catches up.
        if(kind==2 && started && pts>headUs+42000){
            long deadline=System.nanoTime()+250000000;
            while(pts>headUs+42000 && !failed && System.nanoTime()<deadline)sleep(3);
        }
        out.write(packet,offset,len);
        if(kind==2){
            videoUs=pts;
            started=true;
        }
    }
    private static void sleep(long ms)throws IOException{
        try{Thread.sleep(ms);}
        catch(InterruptedException interrupted){
            Thread.currentThread().interrupt();
            throw new InterruptedIOException();
        }
    }
    public void flush() throws IOException {
        // An explicit flush indicates the last picture was delivered.
        long deadline=System.nanoTime()+400000000;
        while(started&&!failed&&headUs<videoUs && System.nanoTime()<deadline)sleep(5);
        out.flush();
    }
    public void close(){
        stopped=true;
        sound.interrupt();
        try{sound.join(500);}
        catch(InterruptedException interrupted){Thread.currentThread().interrupt();}
    }

    private void play(boolean sloths,long limitMs){
        int minimum=AudioTrack.getMinBufferSize(RATE,AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_16BIT);
        try(AudioSink sink=new AudioSink(Math.max(32768,minimum*2))){
            try{
                int count=feed(sloths,limitMs,sink);
                if(count<1)throw new IOException("AAC decode");
                long end=System.nanoTime()+2000000000L;
                while(!stopped && headUs+1000<sink.written*1000000L/RATE &&
                        System.nanoTime()<end){sink.poll();sleep(5);}
            }finally{sink.report("end");}
        }catch(Exception e){
            if(!stopped){failed=true;Log.e(TAG,"playback error "+e);}
        }
    }

    final class AudioSink extends OutputStream {
        final AudioTrack track;
        final long start=System.nanoTime();
        long notice=start+1000000000L,pausedAt,pauseNs,written;
        long maxAhead,maxBehind,first,prev=-1;
        int pauses,peak;
        boolean playing;
        AudioSink(int bytes){
            track=new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .setBufferSizeInBytes(bytes).build();
        }
        void report(String event){
            long now=System.nanoTime();
            long held=pauseNs+(pausedAt>0?now-pausedAt:0);
            Log.i(TAG,event+" wall_ms="+(now-start)/1000000+" video_ms="+videoUs/1000+
                " head_ms="+headUs/1000+" written_frames="+written+" peak="+peak+
                " pauses="+pauses+" held_ms="+held/1000000+" underruns="+track.getUnderrunCount()+
                " maxAhead_ms="+maxAhead/1000+" maxBehind_ms="+maxBehind/1000);
        }
        void poll() throws IOException{
            if(stopped)throw new InterruptedIOException();
            // Fill the track but do not start playback before first video.
            if(videoUs<0)return;
            headUs=Integer.toUnsignedLong(track.getPlaybackHeadPosition())*1000000L/RATE;
            long now=System.nanoTime(),ahead=headUs-videoUs;
            maxAhead=Math.max(maxAhead,ahead);
            maxBehind=Math.max(maxBehind,-ahead);
            if(playing && ahead>105000){
                track.pause();playing=false;
                pausedAt=now;pauses++;
            }else if(!playing && written>=4096 && ahead<=65000){
                track.play();playing=true;
                if(pausedAt!=0){pauseNs+=now-pausedAt;pausedAt=0;}
                if(first==0){first=now;report("start");}
            }
            if(now>=notice){report("progress");notice=now+1000000000L;}
        }
        public void write(int n)throws IOException{throw new IOException("whole PCM packets required");}
        public void write(byte[] bytes,int offset,int len)throws IOException{
            ByteBuffer b=ByteBuffer.wrap(bytes,offset,len).order(ByteOrder.LITTLE_ENDIAN);
            if(b.getInt()!=1||b.getInt()!=len-16||len%4!=0)throw new IOException("invalid AAC packet");
            long pts=b.getLong();
            if(pts<=prev||Math.abs(pts-written*1000000L/RATE)>1000)throw new IOException("noncontiguous AAC PTS");
            prev=pts;
            while(b.hasRemaining())peak=Math.max(peak,Math.abs((int)b.getShort()));
            for(int cursor=16;cursor<len;){
                poll();
                int n=track.write(bytes,offset+cursor,len-cursor,AudioTrack.WRITE_NON_BLOCKING);
                if(n<0||n%4!=0)throw new IOException("AudioTrack write "+n);
                if(n==0)sleep(5);
                cursor+=n;written+=n/4;
            }
        }
        public void close(){
            try{track.pause();track.flush();}
            finally{track.release();}
        }
    }
}
