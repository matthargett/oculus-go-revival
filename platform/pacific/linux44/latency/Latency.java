// SPDX-License-Identifier: GPL-2.0-only
import android.media.*;
import android.os.Build;
import android.os.Looper;
import android.system.Os;
import java.io.File;
import java.util.Arrays;

// Only for a Pacific 4.4 RAM guest with no physical audio devices.
public final class Latency {
    static final int RATE=Markers.RATE, CHUNK=240;
    static void check(boolean ok,String why) {
        if(!ok) throw new IllegalStateException(why);
    }
    static AudioFormat format(int mask) {
        return new AudioFormat.Builder().setChannelMask(mask).setSampleRate(RATE)
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build();
    }
    public static void main(String[] args) {
        int status=1;
        try {
            int request=args.length==0?960:Integer.parseInt(args[0]);
            check(args.length<=1 && (request==960 || request==2048 || request==3072),"unsupported window");
            run(request);
            System.out.println("PASS software stereo timing");
            status=0;
        } catch(Throwable e) {
            e.printStackTrace(System.err);
        }
        System.out.flush();
        System.err.flush();
        System.exit(status);
    }
    static void run(int request) throws Exception {
        check(Os.getuid()==2000 && Build.VERSION.SDK_INT==34 &&
              Os.uname().release.equals("4.4.302-pacific") &&
              new File("/odm/lib/hw/audio.primary.default.so").isFile() &&
              new File("/odm/lib/hw/audio.r_submix.default.so").isFile() &&
              !new File("/dev/snd").exists(),"software-only Pacific RAM guest required");
        if(Looper.myLooper()==null) Looper.prepare();
        int in=AudioFormat.CHANNEL_IN_STEREO,out=AudioFormat.CHANNEL_OUT_STEREO;
        int minIn=AudioRecord.getMinBufferSize(RATE,in,AudioFormat.ENCODING_PCM_16BIT);
        int minOut=AudioTrack.getMinBufferSize(RATE,out,AudioFormat.ENCODING_PCM_16BIT);
        check(minIn>0 && minOut>0,"buffer negotiation");
        AudioRecord rec=new AudioRecord.Builder().setAudioSource(8) // REMOTE_SUBMIX only
            .setAudioFormat(format(in)).setBufferSizeInBytes(Math.max(minIn,8*CHUNK*4)).build();
        AudioTrack track=null;
        try {
            check(rec.getAudioSource()==8 && rec.getSampleRate()==RATE,"input mismatch");
            rec.startRecording();
            check(rec.getRecordingState()==AudioRecord.RECORDSTATE_RECORDING,"no recording");
            AudioTrack.Builder b=new AudioTrack.Builder().setAudioFormat(format(out))
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                .setTransferMode(AudioTrack.MODE_STREAM).setBufferSizeInBytes(Math.max(minOut,4*CHUNK));
            AudioTrack.Builder.class.getMethod("setPerformanceMode",int.class).invoke(b,1);
            track=b.build();
            check(track.getSampleRate()==RATE,"output mismatch");
            System.out.println("latency rate=48000 channels=2 requestedMode=1 actualMode="+
                AudioTrack.class.getMethod("getPerformanceMode").invoke(track)+
                " capacity="+track.getBufferCapacityInFrames());
            measure(track,rec,request);
        } finally {
            if(track!=null) track.release();
            rec.release();
        }
    }

    static void measure(AudioTrack track,AudioRecord rec,int request) throws Exception {
        short[] signal=Markers.make(), data=new short[20*RATE];
        long[] delivery=new long[data.length/2], submitted=new long[Markers.N];
        int[] queued=new int[Markers.N], underruns=new int[Markers.N];
        int[] sizes={track.getBufferSizeInFrames(),0};
        int cursor=0, captured=0, marker=0;
        long begin=System.nanoTime();
        track.play();
        long longest=0, last=begin;
        int initial=track.getUnderrunCount();
        while(cursor<2*(2*Markers.WINDOW+RATE/4) && captured<data.length/2 &&
              System.nanoTime()-begin<12000000000L) {
            if(sizes[1]==0 && cursor>=Markers.WINDOW*2) {
                int actual=track.setBufferSizeInFrames(request);
                check(actual>0 && track.getBufferSizeInFrames()==actual,"buffer resize rejected");
                sizes[1]=actual;
            }
            int head=track.getPlaybackHeadPosition();
            long before=System.nanoTime();
            int written=track.write(signal,cursor,2*CHUNK,AudioTrack.WRITE_NON_BLOCKING);
            check(written>=0 && written%2==0,"track write");
            if(marker<Markers.N && cursor+written>2*Markers.start(marker)) {
                check(cursor<=2*Markers.start(marker),"skipped marker");
                submitted[marker]=before;
                queued[marker]=Markers.start(marker)-head;
                underruns[marker]=track.getUnderrunCount();
                marker++;
            }
            cursor+=written;
            int got=rec.read(data,2*captured,Math.min(2*CHUNK,data.length-2*captured),
                             AudioRecord.READ_NON_BLOCKING);
            long after=System.nanoTime();
            check(got>=0 && got%2==0,"record read");
            Arrays.fill(delivery,captured,captured+got/2,after);
            captured+=got/2;
            longest=Math.max(longest,after-last);
            last=after;
            if(got==0 && written==0) Thread.sleep(1);
        }
        int finalCount=track.getUnderrunCount();
        track.pause();
        track.flush();
        rec.stop();
        System.out.println("latency written="+cursor/2+" captured="+captured+
                           " underruns="+(finalCount-initial)+" longestPollUs="+longest/1000);
        check(marker==Markers.N && sizes[1]>0,"incomplete playback");
        for(int profile=0;profile<2;profile++) {
            long[] delay=new long[Markers.COUNT], depth=new long[Markers.COUNT];
            int first=profile*Markers.COUNT, prev=-1, discontinuities=0, maxSlip=0;
            for(int j=0;j<Markers.COUNT;j++) {
                int id=first+j;
                int left=Markers.locate(signal,id,0,data,captured);
                int right=Markers.locate(signal,id,1,data,captured);
                check(left>=0 && left==right,"missing, duplicated or misaligned stereo marker "+id);
                check(delivery[left]>=submitted[id] && submitted[id]>0,"invalid delivery time");
                delay[j]=(delivery[left]-submitted[id])/1000;
                depth[j]=queued[id];
                int slip=prev<0 ? 0 : left-prev-RATE/10;
                if(slip!=0) discontinuities++;
                maxSlip=Math.max(maxSlip,Math.abs(slip));
                prev=left;
                System.out.println("latency marker="+id+" offset="+(left-Markers.start(id))+
                    " queue="+queued[id]+" delayUs="+delay[j]);
            }
            int xruns=underruns[first+Markers.COUNT-1]-underruns[first];
            System.out.println("latency profile="+profile+" buffer="+sizes[profile]+
                " n="+Markers.COUNT+" p50Us="+Markers.percentile(delay,50)+
                " p95Us="+Markers.percentile(delay,95)+" maxUs="+Markers.percentile(delay,100)+
                " queueP50Frames="+Markers.percentile(depth,50)+" underruns="+xruns+
                " gaps="+discontinuities+" maxSlipFrames="+maxSlip);
        }
    }
}
