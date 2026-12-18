// SPDX-License-Identifier: GPL-2.0-only
// Synthetic probe, run only as shell on the Pacific software-audio test guest.
import android.media.*;
import android.os.Build;
import android.os.Looper;
import android.system.Os;
import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

public final class MediaProof {
    static final String DIR="/data/local/tmp/";
    static void check(boolean ok,String why) {
        if (!ok) throw new IllegalStateException(why);
    }
    static void decode(boolean video) throws Exception {
        String mime=video?"video/hevc":"audio/mp4a-latm";
        String name=video?"c2.android.hevc.decoder":"c2.android.aac.decoder";
        MediaExtractor ex=new MediaExtractor();
        MediaCodec c=null;
        try (FileInputStream in=new FileInputStream(DIR+"step.mp4")) {
            ex.setDataSource(in.getFD());
            MediaFormat fmt=null;
            for (int i=0;i<ex.getTrackCount();i++) {
                MediaFormat f=ex.getTrackFormat(i);
                if (mime.equals(f.getString(MediaFormat.KEY_MIME))) {
                    fmt=f;
                    ex.selectTrack(i);
                    break;
                }
            }
            check(fmt!=null,"no "+mime);
            if (video) fmt.setInteger(MediaFormat.KEY_COLOR_FORMAT,
                MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
            System.out.println("START "+name+" "+fmt);
            c=MediaCodec.createByCodecName(name);
            c.configure(fmt,null,null,0);
            c.start();
            long until=System.nanoTime()+6000000000L;
            MediaCodec.BufferInfo info=new MediaCodec.BufferInfo();
            boolean inputEnd=false,outputEnd=false;
            int count=0,positive=0,prev=0,channels=2;
            long sum=0,first=-1,last=-1;
            while (!outputEnd && System.nanoTime()<until) {
                if (!inputEnd) {
                    int i=c.dequeueInputBuffer(2000);
                    if (i>=0) {
                        int n=ex.readSampleData(c.getInputBuffer(i),0);
                        inputEnd=n<0;
                        c.queueInputBuffer(i,0,Math.max(n,0),inputEnd?0:ex.getSampleTime(),
                            inputEnd?MediaCodec.BUFFER_FLAG_END_OF_STREAM:0);
                        if (!inputEnd) ex.advance();
                    }
                }
                int i=c.dequeueOutputBuffer(info,5000);
                if (i==MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat f=c.getOutputFormat();
                    System.out.println("OUTPUT "+f);
                    if (!video) {
                        check(f.getInteger(MediaFormat.KEY_SAMPLE_RATE)==48000,"sample rate");
                        channels=f.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                        check(channels==2,"stereo");
                    } else check(f.getInteger(MediaFormat.KEY_WIDTH)==128 &&
                                f.getInteger(MediaFormat.KEY_HEIGHT)==96,"size");
                }
                if (i<0) continue;
                outputEnd=(info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM)!=0;
                if (info.size>0 && (info.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG)==0) {
                    ByteBuffer b=c.getOutputBuffer(i).duplicate().order(ByteOrder.LITTLE_ENDIAN);
                    if (first<0) first=info.presentationTimeUs;
                    last=info.presentationTimeUs;
                    if (video) {
                        int a=b.get(info.offset+32)&255, z=b.get(info.offset+96)&255;
                        int expect=count<6?40:200;
                        check(Math.abs(a-expect)<10 && Math.abs(z-(240-expect))<10,
                              "luma mismatch frame="+count+" left="+a+" right="+z);
                        count++;
                    } else {
                        for (int p=info.offset;p+2*channels<=info.offset+info.size;p+=2*channels) {
                            int sample=b.getShort(p);
                            if (prev<=0 && sample>0) positive++;
                            prev=sample;
                            sum+=(long)sample*sample;
                            count++;
                        }
                    }
                }
                c.releaseOutputBuffer(i,false);
            }
            double rms=Math.sqrt(sum/(double)Math.max(1,count));
            double hz=positive*48000.0/Math.max(1,count);
            System.out.println("RESULT "+name+" frames="+count+" eos="+outputEnd+
                    " first_us="+first+" last_us="+last+(video?"":" rms="+rms+" hz="+hz));
            check(outputEnd,"missing EOS");
            if (video) check(count==12 && last-first>900000 && last-first<930000,"HEVC frames");
            else check(count>=46000 && count<=52000 && rms>1000 && rms<4000 &&
                    hz>900 && hz<1100,"AAC tone");
            System.out.println("PASS "+name);
        } finally {
            if (c!=null) c.release();
            ex.release();
        }
    }
    static void player() throws Exception {
        System.out.println("START media.player");
        MediaPlayer p=new MediaPlayer();
        try (FileInputStream in=new FileInputStream(DIR+"tone.m4a")) {
            p.setDataSource(in.getFD());
            p.prepare();
            int duration=p.getDuration(),max=0;
            p.start();
            long start=System.nanoTime();
            do {
                Thread.sleep(50);
                max=Math.max(max,p.getCurrentPosition());
            } while (p.isPlaying() && System.nanoTime()-start<4000000000L);
            System.out.println("RESULT media.player duration_ms="+duration+" max_position_ms="+max+
                               " playing="+p.isPlaying());
            check(duration>=970 && duration<=1050 && max>=800 && !p.isPlaying(),"playback");
            System.out.println("PASS media.player (software sink)");
        } finally {
            p.release();
        }
    }
    public static void main(String[] args) throws Exception {
        check(Os.getuid()==2000 && Build.VERSION.SDK_INT==34 &&
              Os.uname().release.equals("4.4.302-pacific") &&
              new File("/odm/lib/hw/audio.primary.default.so").isFile() &&
              !new File("/dev/snd").exists(),"requires Pacific software audio");
        if (Looper.myLooper()==null) Looper.prepare();
        int bad=0;
        for (String mode:args.length==0?new String[]{"aac","hevc","player"}:args) {
            try {
                if ("player".equals(mode)) player();
                else if ("aac".equals(mode)||"hevc".equals(mode)) decode("hevc".equals(mode));
                else throw new IllegalArgumentException(mode);
            } catch (Throwable t) {
                System.out.println("FAIL "+mode);
                t.printStackTrace();
                bad++;
            }
        }
        check(bad==0,"failures="+bad);
    }
}
