// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

public final class TestMovieClock {
    static void must(boolean ok) { if (!ok) throw new AssertionError(); }
    public static void main(String[] args) {
        must(!MovieClock.reserved(35839,3072,1));
        must(MovieClock.reserved(35840,3072,1));
        must(MovieClock.reserved(12000,3072,0));
        must(MovieClock.initial(3072,1,7696,4104)==3072);
        must(MovieClock.initial(2048,1,16416,4104)==2048);
        must(MovieClock.initial(3072,0,16416,4104)==4104);
        must(MovieClock.initial(3072,0,7696,4104)==3072);
        must(MovieClock.initial(3072,0,17000,4104)==4104);
        MovieClock c=new MovieClock();
        long origin=1000000000L;
        // A smooth synthetic 48 kHz clock with 20 ms mixer lead, 40 ms queue,
        // a timestamp 5 ms old and a 12 ms video lead. Render callbacks are
        // dispatched after sampling, not in chronological order.
        for (int tick=1;tick<=600;tick++) {
            int now=tick*480;
            long ns=origin+MovieClock.nanos(now);
            c.sample(ns,now+2880,now+960,tick<300?4:6,true,now-240,ns-5000000L);
            must(c.targetNs(tick*10000L,ns)==ns);
        }
        for (int i=0;i<180;i++) {
            long pts=i*1000000L/30;
            c.rendered(pts,origin+pts*1000L-12000000L);
        }
        must(c.underruns()==2 && c.stamps()==600);
        String summary=c.summary();
        must(summary.contains("tail_us_p50=60000 ") && summary.contains("head_lag_us_p50=20000 "));
        must(summary.contains("video_minus_audio_us_p50=12000 ") && summary.contains("av_abs_us_p95=12000"));
        must(c.targetNs(6100000,origin+6100000000L)==MovieClock.NO_TIME);
        for (int n:new int[]{2048,3072,4104}) must(MovieClock.larger(n)==(n==2048?3072:4104));
        c=new MovieClock();
        c.sample(origin,0,0,0,false,0,0);
        c.sample(origin,960,480,0,true,1024,origin);
        c.sample(origin,960,480,0,true,240,origin+1);
        c.sample(origin,960,480,0,true,240,origin-MovieClock.FRESH-1);
        must(c.rejected==4 && c.stamps()==0 && c.underruns()==-1);
        must(c.summary().contains("av_abs_us_p95=n/a"));
        c.sample(origin,960,480,0,true,240,origin);
        c.sample(origin+5000000L,960,480,0,true,230,origin+5000000L);
        c.rendered(500000,origin+500000000L);
        must(c.rejected==5 && c.stamps()==1 && c.lastAV().equals("n/a"));
        c=new MovieClock();
        for (int n=0;n<600;n++) {
            int f=n*480;
            c.sample(origin+MovieClock.nanos(f),f+960,f,2,false,0,0);
        }
        must(c.underruns()==0 && c.stamps()==0 && c.summary().contains("tail_us_p50=n/a"));
        c=new MovieClock();
        must(c.awaitSink(origin,origin));
        c.sample(origin+10000000L,3072,0,0,true,0,origin+10000000L);
        must(c.awaitSink(origin+10000000L,origin));
        c.sample(origin+90000000L,4800,1920,0,true,480,origin+90000000L);
        must(!c.awaitSink(origin+90000000L,origin));
        must(c.targetNs(0,origin+90000000L)==origin+80000000L);
        must(c.awaitSink(origin+180000000L,origin+90000000L));
        must(!new MovieClock().awaitSink(origin+160000000L,origin));
        must(MovieClock.pollMs(35000000L,34000000L)==1);
        must(MovieClock.pollMs(43000000L,34000000L)==4);
        System.out.println("PASS synthetic clock alignment, jitter rejection, underruns and growth");
    }
}
