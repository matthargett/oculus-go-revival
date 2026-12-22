// SPDX-License-Identifier: GPL-2.0-only
import android.media.AudioRecord;
import android.media.AudioFormat;
import android.os.Build;
import android.os.Looper;
import android.system.Os;
import java.io.File;
import java.util.Arrays;
public final class CinemaLoop {
    static final int RATE=48000, FRAMES=12*RATE, CHUNK=240;
    static void check(boolean pass,String why) {
        if(!pass)throw new IllegalStateException(why);
    }
    public static void main(String[] args) {
        int result=1;
        try {
            check(args.length==1 && args[0].matches("/data/local/tmp/movie-ready-[0-9]+"),"bad readiness path");
            capture(new File(args[0]));
            System.out.println("PASS software Cinema stereo submix");
            result=0;
        } catch(Throwable e){e.printStackTrace(System.err);}
        System.out.flush();System.err.flush();System.exit(result);
    }
    static void capture(File ready) throws Exception {
        check(Os.getuid()==2000 && Build.VERSION.SDK_INT==34 &&
            Os.uname().release.equals("4.4.302-pacific") &&
            new File("/odm/lib/hw/audio.primary.default.so").isFile() &&
            new File("/odm/lib/hw/audio.r_submix.default.so").isFile() &&
            !new File("/dev/snd").exists() && !new File("/dev/block/bootdevice").exists(),
            "software-only Pacific RAM guest required");
        if(Looper.myLooper()==null)Looper.prepare();
        short[] data=new short[2*FRAMES];
        long[] when=new long[FRAMES];
        int min=AudioRecord.getMinBufferSize(RATE,AudioFormat.CHANNEL_IN_STEREO,AudioFormat.ENCODING_PCM_16BIT);
        check(min>0,"no stereo PCM16 input");
        AudioFormat fmt=new AudioFormat.Builder().setSampleRate(RATE)
            .setChannelMask(AudioFormat.CHANNEL_IN_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build();
        int captured=0;
        AudioRecord r=new AudioRecord.Builder().setAudioSource(8) // REMOTE_SUBMIX, no fallback
            .setAudioFormat(fmt).setBufferSizeInBytes(Math.max(min,4*RATE/4)).build();
        long start=0,end=0,maxPoll=0;
        try {
            check(r.getAudioSource()==8 && r.getSampleRate()==RATE && r.getChannelCount()==2 &&
                r.getAudioFormat()==AudioFormat.ENCODING_PCM_16BIT,"input mismatch");
            r.startRecording();
            check(r.getRecordingState()==AudioRecord.RECORDSTATE_RECORDING,"no submix");
            start=System.nanoTime();
            check(ready.createNewFile(),"cannot signal readiness");
            long last=start;
            while(captured<FRAMES && System.nanoTime()-start<14000000000L) {
                int n=r.read(data,captured*2,2*Math.min(CHUNK,FRAMES-captured),AudioRecord.READ_NON_BLOCKING);
                long after=System.nanoTime();maxPoll=Math.max(maxPoll,after-last);last=after;
                check(n>=0 && (n&1)==0,"read failed");
                Arrays.fill(when,captured,captured+n/2,after);captured+=n/2;
                if(n==0)Thread.sleep(1);
            }
            end=System.nanoTime();
            r.stop();
        } finally {r.release();}
        int nzL=0,nzR=0,different=0;
        for(int j=0;j<captured;j++) {
            if(data[2*j]!=0)nzL++;
            if(data[2*j+1]!=0)nzR++;
            if(data[2*j]!=data[2*j+1])different++;
        }
        System.out.println("movie source=REMOTE_SUBMIX rate=48000 channels=2 frames="+captured+
            " startNs="+start+" elapsedMs="+(end-start)/1000000L+" maxPollUs="+maxPoll/1000L+
            " nonzeroL="+nzL+" nonzeroR="+nzR+" different="+different);
        int hits=Match.analyze(data,captured,when,true);
        check(captured==FRAMES && hits==Reference.frames.length && different>12000,"incomplete stereo evidence");
    }
}
