// SPDX-License-Identifier: GPL-2.0-only
// Shell-only RAM guest test. No microphone fallback and no captured audio saved.
import android.media.*;
import android.os.Build;
import android.os.Looper;
import android.system.Os;
import java.io.File;
import java.util.Arrays;

public final class Submix {
    static final int RATE=Signal.RATE, CHUNK=240;
    static void require(boolean ok,String msg) {
        if(!ok) throw new IllegalStateException(msg);
    }
    static AudioFormat format(int mask) {
        return new AudioFormat.Builder().setChannelMask(mask).setSampleRate(RATE)
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build();
    }
    public static void main(String[] args) throws Exception {
        require(Os.getuid()==2000 && Build.VERSION.SDK_INT==34 && Os.uname().release.equals("4.4.302-pacific") &&
                new File("/odm/lib/hw/audio.primary.default.so").isFile() &&
                new File("/odm/lib/hw/audio.r_submix.default.so").isFile() &&
                !new File("/dev/snd").exists(),"requires the software-only Pacific lab");
        if(Looper.myLooper()==null) Looper.prepare();
        int in=AudioFormat.CHANNEL_IN_STEREO,out=AudioFormat.CHANNEL_OUT_STEREO;
        int minIn=AudioRecord.getMinBufferSize(RATE,in,AudioFormat.ENCODING_PCM_16BIT);
        int minOut=AudioTrack.getMinBufferSize(RATE,out,AudioFormat.ENCODING_PCM_16BIT);
        System.out.println("submix min bytes input="+minIn+" output="+minOut);
        require(minIn>0 && minOut>0,"buffer negotiation");
        AudioRecord record=new AudioRecord.Builder()
            .setAudioSource(8) // MediaRecorder.AudioSource.REMOTE_SUBMIX
            .setAudioFormat(format(in)).setBufferSizeInBytes(Math.max(minIn,8*CHUNK*4)).build();
        AudioTrack track=null;
        try {
            record.startRecording();
            require(record.getRecordingState()==AudioRecord.RECORDSTATE_RECORDING,"recording not started");
            require(record.getAudioSource()==8,"unexpected source");
            AudioTrack.Builder b=new AudioTrack.Builder().setAudioFormat(format(out))
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                .setTransferMode(AudioTrack.MODE_STREAM).setBufferSizeInBytes(Math.max(minOut,4*CHUNK));
            AudioTrack.Builder.class.getMethod("setPerformanceMode",int.class).invoke(b,1);
            track=b.build();
            System.out.println("submix output buffer frames="+track.getBufferSizeInFrames()+" performanceMode="+
                AudioTrack.class.getMethod("getPerformanceMode").invoke(track));
            measure(track,record);
        } finally {
            if(track!=null) track.release();
            record.release();
        }
    }
    static void measure(AudioTrack track,AudioRecord record) throws Exception {
        short[] signal=Signal.stimulus();
        short[] data=new short[2*RATE*2];
        long[] delivered=new long[data.length/2];
        long[] submitted=new long[Signal.START.length];
        int cursor=0,frames=0;
        long begin=System.nanoTime();
        track.play();
        AudioTimestamp out=new AudioTimestamp(),in=new AudioTimestamp();
        boolean outValid=false,inValid=false;
        long last=begin;
        while(frames<data.length/2 && System.nanoTime()-begin<3500000000L) {
            if(cursor<signal.length) {
                long before=System.nanoTime();
                int written=track.write(signal,cursor,Math.min(2*CHUNK,signal.length-cursor),AudioTrack.WRITE_NON_BLOCKING);
                require(written>=0 && written%2==0,"AudioTrack write "+written);
                for(int i=0;i<submitted.length;i++) {
                    int marker=Signal.START[i]*2;
                    if(cursor<=marker && cursor+written>marker) submitted[i]=before;
                }
                cursor+=written;
            }
            int got=record.read(data,2*frames,Math.min(2*CHUNK,data.length-2*frames),AudioRecord.READ_NON_BLOCKING);
            long after=System.nanoTime();
            require(got>=0 && got%2==0,"AudioRecord read "+got);
            Arrays.fill(delivered,frames,frames+got/2,after);
            frames+=got/2;
            if(after-last>40000000L) {
                last=after;
                if(track.getTimestamp(out)) outValid=true;
                if(record.getTimestamp(in,AudioTimestamp.TIMEBASE_MONOTONIC)==AudioRecord.SUCCESS) inValid=true;
            }
            if(cursor==signal.length && frames>=RATE*3/2) break;
            if(got==0) Thread.sleep(1);
        }
        int underruns=track.getUnderrunCount();
        System.out.println("submix frames written="+cursor/2+" read="+frames+" underruns="+underruns);
        System.out.println("submix timestamp out="+outValid+" pos="+out.framePosition+" ns="+out.nanoTime+
                           " in="+inValid+" pos="+in.framePosition+" ns="+in.nanoTime);
        track.stop(); record.stop();
        require(cursor==signal.length && frames>0,"incomplete playback");
        int previous=-1;
        for(int i=0;i<submitted.length;i++) {
            int src=Signal.START[i],dst=Signal.find(signal,src,data,frames);
            require(dst>=0 && submitted[i]>0 && delivered[dst]>=submitted[i],"no matching returned PCM");
            if(i>0) require(Math.abs(dst-previous-(src-Signal.START[i-1]))<CHUNK,"discontinuous PCM");
            previous=dst;
            System.out.println("submix marker="+i+" write_to_read_ms="+(delivered[dst]-submitted[i])/1e6);
        }
        System.out.println("PASS remote submix PCM markers");
    }
}
