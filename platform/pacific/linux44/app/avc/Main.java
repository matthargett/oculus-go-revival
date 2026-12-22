// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.originalmedia;

import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.media.*;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;
import java.io.*;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Locale;

public final class Main extends Activity {
    static final String TAG="OriginalMedia";
    static final String EVEREST="/data/local/tmp/apks/everest.mp4";
    private final StringBuilder lines=new StringBuilder();
    private TextView status;
    private volatile boolean stopped;
    synchronized void log(String s){
        Log.i(TAG,s);
        if(lines.length()<24000)lines.append(s).append('\n');
        String text=lines.toString();
        runOnUiThread(()->status.setText(text));
    }
    @Override public synchronized void dump(String prefix,FileDescriptor fd,PrintWriter writer,String[] args){
        writer.print(lines);
    }
    @Override public void onCreate(Bundle b){
        super.onCreate(b);
        status=new TextView(this);
        setContentView(status);
        new Thread(this::run,"MediaCheck").start();
    }
    @Override public void onDestroy(){
        stopped=true;
        super.onDestroy();
    }
    private void run(){
        int failed=0;
        for(String[] clip:new String[][]{{"mono-control.mp4","mono"},{"bbb.webm","TB"},
                {"sloths-prefix.mp4","SBS"},{"sloths-copy.mp4","SBS"},
                {"bunny-copy.mp4","TB"},{"everest.mp4","TB"}}){
            for(boolean video:new boolean[]{false,true}){
                if(stopped)return;
                try{decode(clip[0],clip[1],video);}
                catch(Exception e){
                    ++failed;
                    log("FAIL "+clip[0]+" "+(video?"video":"audio")+" "+e+
                        (e instanceof MediaCodec.CodecException?" "+((MediaCodec.CodecException)e).getDiagnosticInfo():""));
                }
            }
        }
        log("DONE failures="+failed);
    }
    static double ms(long start){
        return Math.round((System.nanoTime()-start)/10000.0)/100.0;
    }
    private void decode(String name,String layout,boolean video) throws Exception {
        long start=System.nanoTime();
        MediaExtractor ex=new MediaExtractor();
        MediaCodec codec=null;
        try(VideoSink sink=new VideoSink()){
            if(name.equals("everest.mp4")){
                try(FileInputStream in=new FileInputStream(EVEREST)){ex.setDataSource(in.getFD());}
            }else try(AssetFileDescriptor in=getAssets().openFd(name)){
                ex.setDataSource(in.getFileDescriptor(),in.getStartOffset(),in.getLength());
            }
            MediaFormat fmt=null;
            for(int i=0;i<ex.getTrackCount();++i){
                MediaFormat candidate=ex.getTrackFormat(i);
                if(candidate.getString(MediaFormat.KEY_MIME).startsWith(video?"video/":"audio/")){
                    fmt=candidate;
                    ex.selectTrack(i);
                    break;
                }
            }
            if(fmt==null)throw new IOException("missing track");
            String mime=fmt.getString(MediaFormat.KEY_MIME);
            codec=MediaCodec.createDecoderByType(mime);
            String details="";
            if(video){
                int w=fmt.getInteger(MediaFormat.KEY_WIDTH), h=fmt.getInteger(MediaFormat.KEY_HEIGHT);
                if(w<1||h<1||w>4300||h>4300)throw new IOException("out of range");
                MediaCodecInfo.VideoCapabilities caps=codec.getCodecInfo().getCapabilitiesForType(mime).getVideoCapabilities();
                details=" "+layout+" "+w+"x"+h+" advertised="+caps.areSizeAndRateSupported(w,h,30);
                sink.open(w,h);
            }
            log("START "+name+" "+mime+" "+codec.getName()+details);
            codec.configure(fmt,video?sink.surface:null,null,0);
            codec.start();
            MediaCodec.BufferInfo info=new MediaCodec.BufferInfo();
            int samples=0,frames=0,queued=0,channels=0,rate=0,peak=0;
            double sum=0,firstMs=-1;
            long first=-1,last=-1;
            boolean sentEOS=false;
            while(!stopped && ms(start)<3000){
                if(!sentEOS){
                    int i=codec.dequeueInputBuffer(1000);
                    if(i>=0){
                        long size=ex.getSampleSize();
                        ByteBuffer bytes=codec.getInputBuffer(i);
                        if(size>bytes.capacity())throw new IOException("input "+size+">"+bytes.capacity());
                        int n=size<0||queued>=16?-1:ex.readSampleData(bytes,0);
                        sentEOS=n<0;
                        codec.queueInputBuffer(i,0,Math.max(n,0),sentEOS?0:ex.getSampleTime(),
                            sentEOS?MediaCodec.BUFFER_FLAG_END_OF_STREAM:0);
                        if(!sentEOS){queued++;ex.advance();}
                    }
                }
                int i=codec.dequeueOutputBuffer(info,3000);
                if(i==MediaCodec.INFO_OUTPUT_FORMAT_CHANGED && !video){
                    MediaFormat out=codec.getOutputFormat();
                    channels=out.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                    rate=out.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                    if(channels<1||channels>8||rate<=0||out.getInteger(MediaFormat.KEY_PCM_ENCODING,2)!=2)
                        throw new IOException("PCM format "+out);
                }
                if(i<0)continue;
                boolean eos=(info.flags&MediaCodec.BUFFER_FLAG_END_OF_STREAM)!=0;
                boolean payload=info.size>0&&(info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)==0;
                if(payload&&!video){
                    ByteBuffer b=codec.getOutputBuffer(i).duplicate().order(ByteOrder.LITTLE_ENDIAN);
                    for(int p=info.offset;p+2<=info.offset+info.size;p+=2){
                        int sample=b.getShort(p);
                        sum+=(double)sample*sample;
                        peak=Math.max(peak,Math.abs(sample));
                        ++samples;
                    }
                }
                codec.releaseOutputBuffer(i,payload&&video);
                if(payload){
                    if(video)log("OES "+name+" pts_us="+info.presentationTimeUs+sink.latch(layout));
                    if(frames++==0){first=info.presentationTimeUs;firstMs=ms(start);}
                    last=info.presentationTimeUs;
                }
                if(eos||frames>=(video?3:9))break;
            }
            if(frames<1||(!video&&samples==0))throw new IOException("no decoded output");
            log("RESULT "+name+" "+mime+" outputs="+frames+" queued="+queued+" first_ms="+firstMs+
                " elapsed_ms="+ms(start)+" pts_us="+first+".."+last+(video?"":" rate="+rate+" channels="+channels+
                " samples="+samples+" rms="+String.format(Locale.US,"%.2f",Math.sqrt(sum/samples))+" peak="+peak));
        }finally{
            if(codec!=null)codec.release();
            ex.release();
        }
    }
}
