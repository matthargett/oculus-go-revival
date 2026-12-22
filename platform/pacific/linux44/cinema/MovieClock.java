// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

import java.util.Arrays;

// Android's monotonic AudioTimestamp and MediaCodec callbacks use the same
// timebase. Keep their original times even if callback dispatch was delayed.
final class MovieClock {
    static final long NO_TIME=Long.MIN_VALUE;
    static final long FRESH=80000000L;
    static long nanos(long frames) { return frames*1000000000L/48000L; }
    // The decoder reserve sits upstream of AudioTrack. If the queue has
    // filled with small packets the decoder cannot make any further progress.
    static boolean reserved(int decoded,int written,int remaining) {
        return decoded-written>=32768 || remaining==0;
    }
    static int initial(int request,int mode,int minBytes,int capacity) {
        // The submix denies fast mode and can report a higher minimum.
        return mode==1 ? request : Math.min(capacity,Math.max(request,(minBytes+3)/4));
    }
    static int larger(int size) { return size<3072?3072:4104; }
    static final class Values {
        final long[] samples=new long[1024];
        int n;
        void add(long v) { if (n<samples.length) samples[n++]=v; }
        String quantile(int p) {
            if (n==0) return "n/a";
            long[] sorted=Arrays.copyOf(samples,n);
            Arrays.sort(sorted);
            return Long.toString(sorted[(n*p+99)/100-1]);
        }
    }
    private final long[] syncNs=new long[1024], syncFrame=new long[1024];
    private int count;
    private final long[] videoNs=new long[200], videoPts=new long[200];
    private int frames;
    final Values tailUs=new Values(), headLagUs=new Values(), queueFrames=new Values();
    int rejected, firstUnderruns=-1, lastUnderruns=-1, firstHead=-1, lastHead=-1;

    synchronized void sample(long now,int written,int head,int underruns,
                             boolean valid,long frame,long stamp) {
        boolean steady=head>=24000 && head<=264000;
        if (steady) {
            if (firstUnderruns<0) { firstUnderruns=underruns; firstHead=head; }
            lastUnderruns=underruns;
            lastHead=head;
        }
        if (!valid || stamp<=0 || frame<0 || frame>written || now<stamp ||
            now-stamp>FRESH || (count>0 && (stamp<syncNs[count-1] || frame<syncFrame[count-1]))) {
            rejected++;
            return;
        }
        if (count==syncNs.length || (count>0 && stamp==syncNs[count-1])) return;
        long presentedNs=nanos(frame)+(now-stamp);
        if (presentedNs>nanos(written)+2000000L) { rejected++; return; }
        syncNs[count]=stamp;
        syncFrame[count]=frame;
        count++;
        if (steady) {
            // The newest accepted sample's ETA at the software sink. Exclude
            // samples already past the written position (an empty queue).
            if (presentedNs<=nanos(written)) tailUs.add((nanos(written)-presentedNs)/1000);
            headLagUs.add((nanos(head)-presentedNs)/1000);
            queueFrames.add(written-head);
        }
    }
    // Startup uses the same presentation clock as the rest of the stream.
    // The software sink can report zero position before it starts advancing.
    // A stalled or unsupported timestamp must never block video indefinitely.
    synchronized boolean awaitSink(long now,long playNs) {
        if (now-playNs>=160000000L) return false;
        return count==0 || syncFrame[count-1]==0 || now-syncNs[count-1]>FRESH;
    }
    static long pollMs(long left,long lead) {
        return Math.min(4,Math.max(1,(left-lead)/1000000L));
    }
    synchronized long targetNs(long ptsUs,long now) {
        if (count==0 || now-syncNs[count-1]>FRESH) return NO_TIME;
        return syncNs[count-1]+ptsUs*1000L-nanos(syncFrame[count-1]);
    }
    synchronized void rendered(long ptsUs,long ns) {
        if (frames==videoNs.length || ptsUs<0 || ptsUs>=6000000L || ns<=0) return;
        videoNs[frames]=ns;
        videoPts[frames]=ptsUs;
        frames++;
    }
    synchronized int underruns() {
        return firstUnderruns>=0 && firstHead<=28800 && lastHead>=259200
                ? lastUnderruns-firstUnderruns : -1;
    }
    synchronized int stamps() { return count; }
    synchronized String lastAV() {
        long v=frames>0?skew(frames-1):NO_TIME;
        return v==NO_TIME?"n/a":Long.toString(v);
    }
    private long skew(int i) {
        int best=-1;
        long distance=FRESH+1;
        for (int j=0;j<count;j++) {
            long d=Math.abs(videoNs[i]-syncNs[j]);
            if (d<distance) { distance=d; best=j; }
        }
        if (best<0) return NO_TIME;
        long a=nanos(syncFrame[best])+(videoNs[i]-syncNs[best]);
        return (videoPts[i]*1000L-a)/1000L;
    }
    synchronized String summary() {
        Values delta=new Values(), abs=new Values();
        for (int i=0;i<frames;i++) {
            if (videoPts[i]<500000 || videoPts[i]>5500000) continue;
            long us=skew(i);
            if (us==NO_TIME) continue;
            delta.add(us);
            abs.add(Math.abs(us));
        }
        return "stamp_count="+count+" rejected="+rejected+" steady_head="+firstHead+".."+lastHead+
            " underruns_steady="+underruns()+" queue_frames_p50="+queueFrames.quantile(50)+
            " head_lag_us_p50="+headLagUs.quantile(50)+" tail_n="+tailUs.n+
            " tail_us_p50="+tailUs.quantile(50)+" tail_us_p95="+tailUs.quantile(95)+
            " av_n="+delta.n+" video_minus_audio_us_p50="+delta.quantile(50)+
            " av_abs_us_p95="+abs.quantile(95);
    }
}
