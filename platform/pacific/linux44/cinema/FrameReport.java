// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

// Independent of Android so the exact frame accounting and orientation math
// can be exercised on the host. Timestamps in this class are monotonic ns.
final class FrameReport {
    static final int FPS=30, N=180;
    // Prefer integer cadence only when this exact panel mode exists.
    static boolean matches(int fps, float refresh) {
        return (fps==24 || fps==30) && Math.abs(refresh-(fps==24 ? 72f : 60f))<0.1f;
    }
    static final class Layout {
        final int width,height,x,y,rotation;
        Layout(int w,int h) { this(w,h,false); }
        Layout(int w,int h,boolean aligned) {
            // Full SBS 768 x 216, with the left eye first. On the portrait
            // panel the first eye occupies the upper half of the surface.
            boolean portrait=w<h;
            int span=Math.min(Math.max(w,h), Math.min(w,h)*32/9)&~1;
            int band=(span*9/32)&~1;
            if (portrait && aligned) {
                span=Math.min(h,w*3)&~1;
                band=Math.min(w,(span+3)/6*2)&~1;
            }
            width=portrait?band:span;
            height=portrait?span:band;
            x=(w-width)/2;
            y=(h-height)/2;
            rotation=portrait?90:0;
        }
    }

    private final long[] pts=new long[N], output=new long[N], before=new long[N],
            target=new long[N], after=new long[N], picturePts=new long[N],
            picture=new long[N], notify=new long[N];
    private final long[] fed=new long[N], audioTarget=new long[N], play=new long[N];
    private final int[] head=new int[N],written=new int[N],stamps=new int[N];
    final long origin;
    synchronized void input(long us,long ns) {
        int k=index(us);
        if (k>=0) fed[k]=ns;
    }
    synchronized void decision(long us,long audioNs,long played,int h,int w,int n) {
        int k=index(us);
        if (k<0) return;
        audioTarget[k]=audioNs;
        play[k]=played;
        head[k]=h;
        written[k]=w;
        stamps[k]=n;
    }
    synchronized String timing(int k) {
        return " fed_us="+rel(fed[k])+" play_us="+rel(play[k])+
            " sink_target_us="+rel(audioTarget[k])+" head="+head[k]+
            " written="+written[k]+" stamps="+stamps[k];
    }

    private long input;
    private int decoded,released,callbacks,unique,duplicate,invalid,outOfOrder,prior=-1;

    FrameReport(long origin) { this.origin=origin; }
    static int index(long ptsUs) {
        if (ptsUs<0 || ptsUs>=6000000L) return -1;
        int k=(int)((ptsUs*FPS+500000L)/1000000L);
        if (k>=N || ptsUs<k*1000000L/FPS || ptsUs>(k*1000000L+FPS-1)/FPS) return -1;
        return k;
    }
    synchronized void firstInput(long start) { if (input==0) input=start; }
    synchronized void decoded(long us,long time) {
        int k=index(us);
        if (k<0 || output[k]!=0 || input<origin || time<input) { invalid++; return; }
        pts[k]=us;
        output[k]=time;
        decoded++;
    }
    synchronized void released(long us,long start,long when,long done) {
        int k=index(us);
        if (k<0 || after[k]!=0 || output[k]==0 || pts[k]!=us || done<start || start<output[k]) {
            invalid++;
            return;
        }
        before[k]=start;
        target[k]=when;
        after[k]=done;
        released++;
    }
    synchronized void rendered(long us,long time,long delivery) {
        // A codec can post its notification before releaseOutputBuffer
        // returns. Cross-check the two event sets after finishing the stream.
        callbacks++;
        int k=index(us);
        if (k<0 || time<=0 || delivery<=0) { invalid++; return; }
        if (notify[k]!=0) { duplicate++; return; }
        if (k<=prior) outOfOrder++;
        prior=k;
        picturePts[k]=us;
        picture[k]=time;
        notify[k]=delivery;
        unique++;
    }
    synchronized int count() { return unique; }
    private boolean match(int k) {
        return output[k]!=0 && after[k]!=0 && notify[k]!=0 && pts[k]==picturePts[k];
    }
    synchronized boolean complete() {
        if (input==0 || decoded!=N || released!=N || unique!=N || duplicate+invalid+outOfOrder!=0)
            return false;
        for (int i=0;i<N;i++) {
            if (!match(i) || notify[i]<before[i]) return false;
            if (i>0 && (picture[i]<=picture[i-1] || output[i]<after[i-1])) return false;
        }
        return true;
    }
    private String rel(long ns) { return ns==0?"n/a":Long.toString((ns-origin)/1000L); }
    synchronized String row(int k) {
        return "frame="+k+" pts_us="+(output[k]==0?"n/a":Long.toString(pts[k]))+
            " output_us="+rel(output[k])+" release_us="+rel(before[k])+" target_us="+rel(target[k])+
            " returned_us="+rel(after[k])+" rendered_us="+rel(picture[k])+" callback_us="+rel(notify[k]);
    }
    synchronized String first() {
        return "open_ns="+origin+" input_us="+rel(input)+" "+row(0);
    }
    synchronized String summary() {
        int matched=0,gaps=0,regressions=0;
        long last=0;
        MovieClock.Values intervals=new MovieClock.Values();
        MovieClock.Values offset=new MovieClock.Values();
        MovieClock.Values callbackLag=new MovieClock.Values();
        MovieClock.Values releaseCost=new MovieClock.Values();
        for (int k=0;k<N;k++) {
            if (after[k]!=0) releaseCost.add((after[k]-before[k])/1000L);
            if (!match(k)) continue;
            matched++;
            offset.add((picture[k]-target[k])/1000L);
            callbackLag.add((notify[k]-picture[k])/1000L);
            if (last!=0) {
                long delta=picture[k]-last;
                if (delta<=0) regressions++;
                else {
                    intervals.add(delta/1000L);
                    if (delta>50000000L) gaps++;
                }
            }
            last=picture[k];
        }
        return "decoded="+decoded+" released="+released+" callbacks="+callbacks+
            " unique="+unique+" matched="+matched+" missing="+(N-matched)+" duplicate="+duplicate+
            " invalid="+invalid+" out_of_order="+outOfOrder+" nonmonotonic="+regressions+
            " first_to_last_us="+(match(0)&&match(N-1)?Long.toString((picture[N-1]-picture[0])/1000L):"n/a")+
            " interval_us_p50="+intervals.quantile(50)+" interval_us_p95="+intervals.quantile(95)+
            " interval_us_max="+intervals.quantile(100)+" gaps_gt50ms="+gaps+
            " release_cost_us_p95="+releaseCost.quantile(95)+
            " render_minus_target_us_p50="+offset.quantile(50)+" render_minus_target_us_p95="+offset.quantile(95)+
            " callback_lag_us_p95="+callbackLag.quantile(95);
    }
}
