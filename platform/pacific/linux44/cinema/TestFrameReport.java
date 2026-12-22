// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

final class TestFrameReport {
    static final long ZERO=347001000000L;
    static void check(boolean ok) { if (!ok) throw new AssertionError(); }
    static void bounds(int w,int h,int x,int y,int bw,int bh,int rot) {
        FrameReport.Layout b=new FrameReport.Layout(w,h);
        check(x==b.x && y==b.y && bw==b.width && bh==b.height && rot==b.rotation);
        check(b.width+b.x<=w && b.height+b.y<=h && b.x>=0 && b.y>=0);
        // Full-SBS left-eye viewport is centered on one quarter of the long axis.
        check(rot==90 ? y+bh/4==h/4 : x+bw/4==w/4);
    }
    static long pts(int k) { return k*1000000L/30; }
    static FrameReport run(int missing, int retimed, int broken) {
        FrameReport f=new FrameReport(ZERO);
        f.input(pts(2),ZERO+100000L);
        f.decision(pts(2),ZERO+1000000L,ZERO+30000L,7,123,9);
        check(f.timing(2).equals(" fed_us=100 play_us=30 sink_target_us=1000 head=7 written=123 stamps=9"));
        check(f.timing(0).contains(" sink_target_us=n/a "));
        f.firstInput(ZERO+1000000L);
        f.firstInput(ZERO+2000000L);
        for (int i=0;i<180;i++) {
            long us=pts(i),ns=ZERO+1000*us;
            f.decoded(us,ns+2500000L);
            long frame=ns+4000000L;
            if (i==broken) frame-=40000000L;
            // Emulate the callback racing the return of releaseOutputBuffer.
            if (i!=missing) f.rendered(us+(i==retimed?1:0),frame,ns+5000000L);
            f.released(us,ns+3000000L,ns+3500000L,ns+5400000L);
        }
        return f;
    }
    public static void main(String[] a) {
        check(FrameReport.matches(24,72.00001f) && FrameReport.matches(30,59.94f));
        check(!FrameReport.matches(30,72f) && !FrameReport.matches(24,60f));
        check(!FrameReport.matches(25,60f) && !FrameReport.matches(30,Float.NaN));
        bounds(1440,2560,360,0,720,2560,90);
        FrameReport.Layout aligned=new FrameReport.Layout(1440,2560,true);
        check(aligned.x==293 && aligned.y==0 && aligned.width==854 &&
                aligned.height==2560 && aligned.rotation==90);
        check(Math.abs(aligned.width*180f/256f-600f)<0.5f);
        aligned=new FrameReport.Layout(720,2560,true);
        check(aligned.width==720 && aligned.height==2160 && aligned.y==200);
        aligned=new FrameReport.Layout(2560,1440,true);
        check(aligned.width==2560 && aligned.height==720 && aligned.y==360);
        bounds(2560,1440,0,360,2560,720,0);
        bounds(720,2560,0,0,720,2560,90);
        bounds(1024,288,0,0,1024,288,0);
        check(FrameReport.index(-1)<0 && FrameReport.index(16666)<0 && FrameReport.index(6000000)<0);
        for(int i=0;i<180;i++) check(FrameReport.index(pts(i))==i);
        FrameReport ok=run(-1,-1,-1);
        check(ok.complete() && ok.count()==180);
        check(ok.first().contains("input_us=1000 frame=0 pts_us=0 output_us=2500"));
        check(ok.summary().contains("first_to_last_us=5966666 interval_us_p50=33333 interval_us_p95=33334"));
        check(ok.summary().contains("release_cost_us_p95=2400"));
        check(ok.summary().contains("render_minus_target_us_p50=500"));
        check(ok.summary().contains("callback_lag_us_p95=1000"));
        ok.rendered(0,ZERO+4000000L,ZERO+8000000L);
        check(!ok.complete() && ok.summary().contains("duplicate=1"));
        FrameReport gap=run(45,-1,-1);
        check(!gap.complete() && gap.summary().contains("matched=179 missing=1"));
        check(gap.summary().contains("gaps_gt50ms=1"));
        gap.rendered(pts(45),ZERO+1504000000L,ZERO+6100000000L);
        check(!gap.complete() && gap.summary().contains("out_of_order=1"));
        check(!run(0,-1,-1).complete() && !run(179,-1,-1).complete());
        check(!run(-1,30,-1).complete() && !run(-1,-1,45).complete());
        FrameReport invalid=run(-1,-1,-1);
        invalid.decoded(0,ZERO);
        invalid.released(0,ZERO,ZERO,ZERO);
        invalid.rendered(4000,0,0);
        check(!invalid.complete() && invalid.summary().contains("invalid=3"));
        System.out.println("PASS full-SBS geometry, first/output timeline, PTS matching, gaps, repeats, ordering and invalid times");
    }
}
