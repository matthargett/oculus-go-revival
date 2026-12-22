// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

import android.media.*;
import android.os.Process;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import static org.gorevival.cinema14.Cinema.*;

// Keep a bounded decoded reserve. Binder decoder work is never
// performed on the audio-priority thread that feeds the software mixer.
final class AudioFeed implements AutoCloseable {
    static final int MAX=4104;
    static final short[] EOS=new short[0];
    final Cinema owner;
    final int request;
    final boolean low,adaptive;
    final MovieClock clock=new MovieClock();
    final ArrayBlockingQueue<short[]> packets=new ArrayBlockingQueue<>(48);
    final CountDownLatch reserve=new CountDownLatch(1);
    final CountDownLatch primed=new CountDownLatch(1), begin=new CountDownLatch(1),
                         started=new CountDownLatch(1), drained=new CountDownLatch(1);
    final Thread decoder,writer;
    final long limit=System.nanoTime()+18000000000L;
    volatile boolean closed;
    volatile Exception failure;
    volatile int head,written,underruns,effective,beforeDrain=-1,adaptCount,decoded;
    volatile long playNs,firstHeadNs;
    volatile double rms;

    AudioFeed(Cinema cinema,int frames,boolean fast,boolean adapt) {
        owner=cinema;
        request=frames;
        low=fast;
        adaptive=adapt;
        decoder=new Thread(new Runnable() { public void run() {
            try { decode(); } catch (Exception e) { failed(e); }
        }},"CinemaAAC");
        writer=new Thread(new Runnable() { public void run() {
            try { output(); } catch (Exception e) { failed(e); }
        }},"CinemaAudio");
        decoder.start();
        writer.start();
    }
    synchronized void failed(Exception e) {
        if (!closed && failure==null) failure=e;
    }
    void healthy() throws Exception {
        if (failure!=null) throw failure;
        check(!closed && !owner.stopped && System.nanoTime()<limit,"audio cancelled or stalled");
    }
    void await(CountDownLatch latch) throws Exception {
        while (!latch.await(20,TimeUnit.MILLISECONDS)) healthy();
        healthy();
    }
    void start() throws Exception {
        await(primed);
        await(reserve);
        log("preroll decoded=%d written=%d pending=%d",decoded,written,packets.size());
        begin.countDown();
        await(started);
    }
    void put(short[] data) throws Exception {
        while (!packets.offer(data,20,TimeUnit.MILLISECONDS)) healthy();
    }
    void decode() throws Exception {
        long sum=0;
        try (Cinema.Stream a=owner.new Stream(AAC,null)) {
            while (!a.endOut) {
                healthy();
                int i=a.next();
                if (i<0) continue;
                short[] block=null;
                if (a.info.size>0) {
                    check(a.info.size%4==0 && a.info.size<=16384,"unexpected AAC packet");
                    ByteBuffer b=a.codec.getOutputBuffer(i).duplicate().order(ByteOrder.LITTLE_ENDIAN);
                    b.position(a.info.offset);
                    block=new short[a.info.size/2];
                    b.asShortBuffer().get(block);
                }
                a.codec.releaseOutputBuffer(i,false);
                if (block!=null) {
                    for (short v:block) sum+=(long)v*v;
                    decoded+=block.length/2;
                    put(block);
                    if (MovieClock.reserved(decoded,written,packets.remainingCapacity()))
                        reserve.countDown();
                }
            }
        }
        rms=Math.sqrt(sum/(double)Math.max(1,2*decoded));
        check(decoded>=286000 && decoded<=291000 && rms>50,"bad streaming PCM");
        reserve.countDown();
        put(EOS);
    }
    private static int mode(AudioTrack t) throws Exception {
        // Public Android 8+ methods. The lab's compile-only android.jar is API 25.
        return (Integer)AudioTrack.class.getMethod("getPerformanceMode").invoke(t);
    }
    void output() throws Exception {
        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO);
        int minBytes=AudioTrack.getMinBufferSize(RATE,AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_16BIT);
        check(minBytes>0,"min buffer");
        AudioTrack.Builder b=new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
            .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setBufferSizeInBytes(Math.max(minBytes,4*MAX)).setTransferMode(AudioTrack.MODE_STREAM);
        if (low) AudioTrack.Builder.class.getMethod("setPerformanceMode",int.class).invoke(b,1);
        AudioTrack t=b.build();
        try {
            check(t.getState()==AudioTrack.STATE_INITIALIZED && t.getSampleRate()==RATE && t.getChannelCount()==2,
                    "expected stereo 48 kHz output");
            int target=MovieClock.initial(request,mode(t),minBytes,t.getBufferCapacityInFrames());
            check(t.setBufferSizeInFrames(target)>0,"setBufferSizeInFrames");
            effective=t.getBufferSizeInFrames();
            int threshold=(Integer)AudioTrack.class.getMethod("setStartThresholdInFrames",int.class)
                    .invoke(t,effective);
            log("stream requested=%d actual=%d capacity=%d minBytes=%d threshold=%d mode_requested=%d mode_actual=%d adaptive=%s priority=%d",
                request,effective,t.getBufferCapacityInFrames(),minBytes,threshold,low?1:0,mode(t),adaptive,
                Process.getThreadPriority(Process.myTid()));
            feed(t);
        } finally { t.release(); }
    }
    void feed(AudioTrack t) throws Exception {
        short[] block=null;
        int index=0,lastUnders=0;
        long lastSample=0,lastGrow=0,lastPoll=0,maxGap=0;
        int emptyPolls=0;
        AudioTimestamp ts=new AudioTimestamp();
        while (true) {
            healthy();
            if (block==null) {
                block=packets.poll(2,TimeUnit.MILLISECONDS);
                if (block==null && playNs!=0) emptyPolls++;
                index=0;
            }
            boolean idle=true;
            if (block!=null && block!=EOS) {
                int n=t.write(block,index,Math.min(960,block.length-index),AudioTrack.WRITE_NON_BLOCKING);
                check(n>=0 && n%2==0,"AudioTrack write");
                idle=n==0;
                written+=n/2;
                index+=n;
                if (index==block.length) block=null;
            }
            if (playNs==0) {
                if (written<effective) { if (idle) Thread.sleep(1); continue; }
                primed.countDown();
                await(begin);
                playNs=System.nanoTime();
                t.play();
                started.countDown();
            }
            long now=System.nanoTime();
            if (lastPoll!=0 && block!=EOS) maxGap=Math.max(maxGap,now-lastPoll);
            lastPoll=now;
            if (now-lastSample>=10000000L) {
                head=Math.max(head,t.getPlaybackHeadPosition());
                if (head>0 && firstHeadNs==0) firstHeadNs=now;
                underruns=t.getUnderrunCount();
                boolean valid=t.getTimestamp(ts);
                clock.sample(System.nanoTime(),written,head,underruns,valid,ts.framePosition,ts.nanoTime);
                lastSample=now;
                if (block==EOS && beforeDrain<0) beforeDrain=underruns;
                if (adaptive && block!=EOS && underruns>lastUnders && effective<MAX &&
                        now-lastGrow>=250000000L) {
                    int old=effective;
                    int result=t.setBufferSizeInFrames(MovieClock.larger(old));
                    effective=t.getBufferSizeInFrames();
                    if (effective>old) adaptCount++;
                    lastGrow=now;
                    log("resize head=%d underruns=%d old=%d new=%d status=%d",head,underruns,old,effective,result);
                }
                lastUnders=underruns;
                if (block==EOS && head>=written) {
                    // Do not turn an intentional end of stream into a steady-state xrun.
                    long end=System.nanoTime()+120000000L;
                    while (!closed && System.nanoTime()<end) Thread.sleep(4);
                    log("writer max_gap_us=%d empty_polls=%d",maxGap/1000,emptyPolls);
                    drained.countDown();
                    return;
                }
            }
            if (idle) Thread.sleep(2);
        }
    }
    public void close() {
        closed=true;
        decoder.interrupt();
        writer.interrupt();
        try { decoder.join(750); writer.join(750); }
        catch (InterruptedException e) { Thread.currentThread().interrupt(); }
    }
}
