// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

import android.app.Activity;
import android.content.Intent;
import android.content.res.AssetFileDescriptor;
import android.graphics.Matrix;
import android.graphics.SurfaceTexture;
import android.media.*;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.system.Os;
import android.util.Log;
import android.view.*;
import java.io.File;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Locale;

// Android 14 software lab. One prepacked full-SBS movie, left eye first.
// As in Go Cinema the playback clock belongs to the audio sink.
public final class Cinema extends Activity implements TextureView.SurfaceTextureListener {
    static final String TAG="PacificCinema";
    static final int RATE=48000;
    static final String HEVC="c2.android.hevc.decoder", AAC="c2.android.aac.decoder";
    TextureView screen;
    Handler main;
    volatile boolean stopped;
    volatile int updates,rendered;
    volatile long videoUs=-1,renderNs;
    boolean launched;
    int surfaceRotation=-1; // TextureView applies its own transform.
    private FrameReport report;
    private boolean panelClip, alignedClip;

    static void log(String fmt,Object... v) { Log.i(TAG,String.format(Locale.US,fmt,v)); }
    static void check(boolean yes,String why) { if (!yes) throw new IllegalStateException(why); }
    void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        main=new Handler();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams lp=getWindow().getAttributes();
        Display display=getWindowManager().getDefaultDisplay();
        Display.Mode current=display.getMode();
        for (Display.Mode mode:display.getSupportedModes()) {
            if (mode.getPhysicalWidth()!=current.getPhysicalWidth() ||
                mode.getPhysicalHeight()!=current.getPhysicalHeight() ||
                !FrameReport.matches(FrameReport.FPS,mode.getRefreshRate())) continue;
            lp.preferredDisplayModeId=mode.getModeId();
            getWindow().setAttributes(lp);
            break;
        }
        log("cadence fps=%d active=%.3f preferred_mode=%d",FrameReport.FPS,
            current.getRefreshRate(),lp.preferredDisplayModeId);
        immersive();
        // A launcher opens the streaming player. Preserve the explicit
        // component-only and stream_frames controls used for comparisons.
        Intent intent=getIntent();
        boolean launcher=Intent.ACTION_MAIN.equals(intent.getAction()) &&
            intent.hasCategory(Intent.CATEGORY_LAUNCHER) && !intent.hasExtra("stream_frames");
        if (intent.getBooleanExtra("direct_surface",launcher)) {
            setContentView(new DirectMovie(this));
            return;
        }
        screen=new TextureView(this);
        screen.setOpaque(false);
        screen.setSurfaceTextureListener(this);
        setContentView(screen);
    }
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) immersive();
    }
    @Override public void onPause() {
        stopped=true;
        super.onPause();
        if (!isFinishing()) finish();
    }
    void fit(int w,int h) {
        // One half of the long display dimension per eye. The encoded
        // margins keep each eye's picture centered with the original 16:9 aspect.
        float span=Math.min(Math.max(w,h),Math.min(w,h)*32f/9f);
        Matrix m=new Matrix();
        m.setScale(span/w,span*9f/(32f*h),w/2f,h/2f);
        if (w<h) m.postRotate(90,w/2f,h/2f);
        screen.setTransform(m);
        log("window=%dx%d turn=%d hz=%.2f",w,h,w<h?90:0,
            getWindowManager().getDefaultDisplay().getRefreshRate());
    }
    public void onSurfaceTextureSizeChanged(SurfaceTexture st,int w,int h) { fit(w,h); }
    public boolean onSurfaceTextureDestroyed(SurfaceTexture st) { stopped=true; return true; }
    public void onSurfaceTextureUpdated(SurfaceTexture st) { updates++; }
    public void onSurfaceTextureAvailable(SurfaceTexture st,int w,int h) {
        fit(w,h);
        if (launched || stopped) return;
        launched=true;
        launchMovie(new Surface(st),-1);
    }
    Thread launchMovie(final Surface surface,int rotation) {
        final boolean direct=rotation>=0;
        surfaceRotation=rotation;
        if (direct) updates=-1; // No TextureView on this path.
        Thread worker=new Thread(new Runnable() {
            public void run() {
                try {
                    if (stopped) return;
                    check(Os.uname().release.equals("4.4.302-pacific") &&
                            new File("/odm/lib/hw/audio.primary.default.so").isFile() &&
                            !new File("/dev/snd").exists(),"requires Pacific software sink");
                    alignedClip=getIntent().getBooleanExtra("aligned_clip",false);
                    panelClip=alignedClip || getIntent().getBooleanExtra("panel_clip",false);
                    check(!panelClip || rotation==90,"panel clip requires a portrait direct surface");
                    if (direct) log("aligned_clip=%s",alignedClip);
                    if (direct) log("panel_clip=%s codec_rotation=%d",panelClip,panelClip?0:rotation);
                    int frames=getIntent().getIntExtra("stream_frames",direct?3072:0);
                    check(!direct || frames!=0,"direct surface requires streaming audio");
                    if (direct || (frames!=0 && getIntent().getBooleanExtra("frame_samples",false)))
                        report=new FrameReport(System.nanoTime());
                    if (frames==0) play(surface);
                    else stream(surface,frames,getIntent().getBooleanExtra("low_latency",true),
                            getIntent().getBooleanExtra("adaptive",true));
                } catch (Exception e) {
                    if (!stopped) Log.e(TAG,"FAIL",e);
                    else log("cancelled");
                } finally {
                    if (!direct) surface.release(); // DirectMovie owns the holder.
                    main.post(new Runnable() { public void run() { finish(); } });
                }
            }
        },"Cinema");
        worker.start();
        return worker;
    }

    // Each decoder owns its own extraction cursor. No untrusted media path.
    final class Stream implements AutoCloseable {
        final MediaExtractor ex=new MediaExtractor();
        final MediaCodec.BufferInfo info=new MediaCodec.BufferInfo();
        final FrameReport video;
        MediaCodec codec;
        boolean endIn,endOut;
        Stream(String name,Surface surface) throws Exception {
            this(name,surface,main,null);
        }
        Stream(String name,Surface surface,Handler callback,MovieClock clock) throws Exception {
            video=surface==null?null:report;
            try (AssetFileDescriptor fd=getAssets().openFd(alignedClip?"aligned.mp4":panelClip?"panel.mp4":"cinema.mp4")) {
                ex.setDataSource(fd.getFileDescriptor(),fd.getStartOffset(),fd.getLength());
                String mime=surface==null?"audio/mp4a-latm":"video/hevc";
                for (int i=0;i<ex.getTrackCount();i++) {
                    MediaFormat fmt=ex.getTrackFormat(i);
                    if (!mime.equals(fmt.getString(MediaFormat.KEY_MIME))) continue;
                    ex.selectTrack(i);
                    if (surface!=null && surfaceRotation>=0)
                        fmt.setInteger(MediaFormat.KEY_ROTATION,panelClip?0:surfaceRotation);
                    log("open %s %s",name,fmt);
                    codec=MediaCodec.createByCodecName(name);
                    codec.configure(fmt,surface,null,0);
                    if (surface!=null) codec.setOnFrameRenderedListener(new MediaCodec.OnFrameRenderedListener() {
                        public void onFrameRendered(MediaCodec mc,long pts,long ns) {
                            long delivered=video==null?0:System.nanoTime();
                            if (pts>=0 && pts<6100000) {
                                videoUs=pts;
                                renderNs=ns;
                                if (clock!=null) clock.rendered(pts,ns);
                                rendered++;
                            }
                            if (video!=null && pts!=Long.MAX_VALUE) video.rendered(pts,ns,delivered);
                        }
                    },callback);
                    codec.start();
                    return;
                }
                throw new IllegalStateException("missing "+mime);
            } catch (Exception e) { close(); throw e; }
        }
        int next() {
            check(!stopped,"paused");
            if (!endIn) {
                int i=codec.dequeueInputBuffer(1500);
                if (i>=0) {
                    int n=ex.readSampleData(codec.getInputBuffer(i),0);
                    endIn=n<0;
                    codec.queueInputBuffer(i,0,Math.max(n,0),endIn?0:ex.getSampleTime(),
                        endIn?MediaCodec.BUFFER_FLAG_END_OF_STREAM:0);
                    if (!endIn) {
                        if (video!=null) {
                            long now=System.nanoTime();
                            video.firstInput(now);
                            video.input(ex.getSampleTime(),now);
                        }
                        ex.advance();
                    }
                }
            }
            int i=codec.dequeueOutputBuffer(info,4000);
            if (video!=null && i>=0 && info.size>0 && (info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)==0)
                video.decoded(info.presentationTimeUs,System.nanoTime());
            if (i==MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat fmt=codec.getOutputFormat();
                log("format %s",fmt);
                if (fmt.containsKey(MediaFormat.KEY_SAMPLE_RATE)) {
                    check(fmt.getInteger(MediaFormat.KEY_SAMPLE_RATE)==RATE &&
                          fmt.getInteger(MediaFormat.KEY_CHANNEL_COUNT)==2,"expected stereo 48 kHz");
                }
            }
            if (i>=0) endOut=(info.flags&MediaCodec.BUFFER_FLAG_END_OF_STREAM)!=0;
            return i;
        }
        public void close() { if (codec!=null) codec.release(); ex.release(); }
    }

    // The clip is short, so predecode 1.1 MiB of PCM. This makes the test
    // insensitive to concurrent audio decoding stalls on the Go.
    short[] decodeAudio() throws Exception {
        short[] pcm=new short[RATE*2*7];
        int samples=0;
        long sum=0;
        long deadline=System.nanoTime()+10000000000L;
        try (Stream a=new Stream(AAC,null)) {
            while (!a.endOut) {
                check(System.nanoTime()<deadline,"AAC timeout");
                int i=a.next();
                if (i<0) continue;
                if (a.info.size>0) {
                    ByteBuffer b=a.codec.getOutputBuffer(i).duplicate().order(ByteOrder.LITTLE_ENDIAN);
                    b.position(a.info.offset);
                    b.asShortBuffer().get(pcm,samples,a.info.size/2);
                    samples+=a.info.size/2;
                }
                a.codec.releaseOutputBuffer(i,false);
            }
        }
        for (int i=0;i<samples;i++) sum+=(long)pcm[i]*pcm[i];
        double rms=Math.sqrt(sum/(double)Math.max(1,samples));
        log("AAC frames=%d rms=%.1f",samples/2,rms);
        check(samples/2>=286000 && samples/2<=291000 && rms>50,"bad PCM");
        return java.util.Arrays.copyOf(pcm,samples);
    }
    void stream(Surface surface,int frames,boolean low,boolean adaptive) throws Exception {
        check(frames==2048 || frames==3072 || frames==4104,"use 2048, 3072 or 4104 stream_frames");
        long open=System.nanoTime();
        boolean direct=surfaceRotation>=0;
        boolean streamReady=false;
        boolean waitForSink=direct && getIntent().getBooleanExtra("wait_sink",true);
        int leadMs=direct?getIntent().getIntExtra("lead_ms",15):15;
        check(leadMs>=5 && leadMs<=50,"lead_ms out of range");
        long lead=leadMs*1000000L;
        if (direct) log("pacing wait_sink=%s lead_ms=%d",waitForSink,leadMs);
        HandlerThread callbacks=new HandlerThread("CinemaPTS");
        callbacks.start();
        try (AudioFeed audio=new AudioFeed(this,frames,low,adaptive);
             Stream v=new Stream(HEVC,surface,new Handler(callbacks.getLooper()),audio.clock)) {
            int queued=0,late=0,fromTimestamp=0;
            long prev=-1;
            while (!v.endOut) {
                audio.healthy();
                int i=v.next();
                if (i<0) continue;
                long pts=v.info.presentationTimeUs;
                if (v.info.size==0 || (v.info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)!=0) {
                    v.codec.releaseOutputBuffer(i,false);
                    continue;
                }
                if (queued==0) {
                    audio.start();
                    log("stream ready_ms=%.1f prime_frames=%d",(audio.playNs-open)/1e6,audio.written);
                }
                check(pts>prev,"nonmonotonic PTS");
                prev=pts;
                long now,target;
                boolean timestamp;
                for (;;) {
                    audio.healthy();
                    now=System.nanoTime();
                    if (queued==0 && waitForSink && audio.clock.awaitSink(now,audio.playNs)) {
                        Thread.sleep(1);
                        continue;
                    }
                    target=audio.clock.targetNs(pts,now);
                    timestamp=target!=MovieClock.NO_TIME;
                    if (!timestamp) target=now+pts*1000L-MovieClock.nanos(audio.head);
                    if (target-now<=lead || audio.drained.getCount()==0) break;
                    Thread.sleep(leadMs==15?Math.min(4,(target-now-10000000L)/1000000L):MovieClock.pollMs(target-now,lead));
                }
                if (timestamp) fromTimestamp++;
                if (target<now-33333000L) late++;
                long when=Math.max(now,Math.min(target,now+lead));
                long submit=report==null?0:System.nanoTime();
                v.codec.releaseOutputBuffer(i,when);
                if (report!=null) {
                    report.released(pts,submit,when,System.nanoTime());
                    report.decision(pts,timestamp?target:0,audio.playNs,audio.head,audio.written,audio.clock.stamps());
                    if (queued==0) log("movie first_submit %s",report.first());
                }
                queued++;
                if (queued%30==0) {
                    log("stream queued=%d pts_us=%d rendered=%d video_us=%d texture=%d written=%d head=%d xruns=%d buffer=%d ts_n=%d av_us=%s",
                        queued,pts,rendered,videoUs,updates,audio.written,audio.head,audio.underruns,
                        audio.effective,audio.clock.stamps(),audio.clock.lastAV());
                }
            }
            long drain=System.nanoTime()+900000000L;
            while (!stopped && System.nanoTime()<drain) {
                audio.healthy();
                boolean caughtUp=direct?report.count()==FrameReport.N:(rendered>=175 && updates>=175);
                if (audio.drained.getCount()==0 && caughtUp) break;
                Thread.sleep(10);
            }
            audio.healthy();
            boolean played=queued==180 && (direct || (rendered>=170 && updates>=160)) &&
                audio.head>=285000 && audio.written==audio.decoded && audio.drained.getCount()==0;
            log("stream stats %s",audio.clock.summary());
            streamReady=played && audio.clock.underruns()==0;
            log("%s stream software requested=%d final=%d grows=%d decoded=%d rms=%.1f written=%d head=%d drained=%s underruns_before_drain=%d underruns_steady=%d queued=%d rendered=%d texture=%d late=%d ts_paced=%d first_head_ms=%.1f elapsed_ms=%.1f",
                direct?"DIRECT":(streamReady?"PASS":"INCOMPLETE"),frames,audio.effective,audio.adaptCount,audio.decoded,audio.rms,
                audio.written,audio.head,audio.drained.getCount()==0,audio.beforeDrain,audio.clock.underruns(),
                queued,rendered,updates,late,fromTimestamp,
                audio.firstHeadNs==0?-1:(audio.firstHeadNs-audio.playNs)/1e6,(System.nanoTime()-audio.playNs)/1e6);
        } finally {
            callbacks.quitSafely();
            if (report!=null) {
                // Count only notifications the codec actually delivered.
                // A callback thread that fails to drain is inconclusive.
                if (!stopped) callbacks.join(500);
                log("movie first %s",report.first());
                log("movie last %s",report.row(FrameReport.N-1));
                log("movie path=%s callbacks_stopped=%s %s",direct?"direct":"texture",
                    !callbacks.isAlive(),report.summary());
                if (!stopped && getIntent().getBooleanExtra("frame_samples",false)) {
                    for (int i=0;i<FrameReport.N && !stopped;i++)
                        log("movie sample %s%s",report.row(i),report.timing(i));
                }
            }
        }
        if (direct) {
            boolean exact=!callbacks.isAlive() && report.complete();
            log("%s direct audio_steady_and_queued=%s exact_callbacks=%s",
                !stopped && streamReady && exact?"CODEC_COMPLETE":"INCOMPLETE",streamReady,exact);
        }
    }
    void play(Surface surface) throws Exception {
        long start=System.nanoTime();
        short[] pcm=decodeAudio();
        AudioTrack track=new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
            .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
            .setBufferSizeInBytes(pcm.length*2).setTransferMode(AudioTrack.MODE_STATIC).build();
        try (Stream v=new Stream(HEVC,surface)) {
            int written=track.write(pcm,0,pcm.length);
            check(written==pcm.length,"short audio write "+written);
            log("ready_ms=%.1f buffered_frames=%d audio_session=%d",(System.nanoTime()-start)/1e6,
                written/2,track.getAudioSessionId());
            render(v,track);
        } finally { track.release(); }
    }
    void render(Stream v, AudioTrack track) throws Exception {
        int queued=0,late=0,peakHead=0,timestamps=0;
        long playNs=0,prev=-1,firstHeadNs=0,deadline=System.nanoTime()+12000000000L;
        AudioTimestamp stamp=new AudioTimestamp();
        while (!v.endOut) {
            check(System.nanoTime()<deadline,"HEVC timeout");
            int i=v.next();
            if (i<0) continue;
            long pts=v.info.presentationTimeUs;
            if (v.info.size==0 || (v.info.flags&MediaCodec.BUFFER_FLAG_CODEC_CONFIG)!=0) {
                v.codec.releaseOutputBuffer(i,false);
                continue;
            }
            if (queued==0) { playNs=System.nanoTime(); track.play(); }
            check(pts>prev,"nonmonotonic PTS");
            prev=pts;
            long audioUs;
            int head;
            do {
                check(!stopped && System.nanoTime()<deadline,"playback interrupted");
                head=track.getPlaybackHeadPosition();
                peakHead=Math.max(peakHead,head);
                if (head>0 && firstHeadNs==0) firstHeadNs=System.nanoTime();
                audioUs=peakHead*1000000L/RATE;
                if (pts-audioUs<=15000 || peakHead>=286000) break;
                Thread.sleep(Math.min(5,(pts-audioUs-10000)/1000));
            } while (true);
            if (audioUs-pts>33333) late++;
            long now=System.nanoTime();
            v.codec.releaseOutputBuffer(i,now+Math.max(0,pts-audioUs)*1000L);
            queued++;
            if (queued%30==0) {
                boolean valid=track.getTimestamp(stamp);
                if (valid) timestamps++;
                long alignedDelta=valid && renderNs>0 ?
                    videoUs-(stamp.framePosition*1000000L/RATE+(renderNs-stamp.nanoTime)/1000L):Long.MIN_VALUE;
                log("clock queued=%d pts_us=%d rendered=%d video_us=%d texture=%d audio_head=%d ts=%s ts_frame=%d ts_ns=%d render_ns=%d video_minus_audio_us=%s",
                    queued,pts,rendered,videoUs,updates,head,valid,valid?stamp.framePosition:-1,valid?stamp.nanoTime:-1,
                    renderNs,alignedDelta==Long.MIN_VALUE?"n/a":Long.toString(alignedDelta));
            }
        }
        long drain=System.nanoTime()+550000000L;
        while (!stopped && System.nanoTime()<drain) {
            peakHead=Math.max(peakHead,track.getPlaybackHeadPosition());
            if (peakHead>=286000 && updates>=175 && rendered>=175) break;
            Thread.sleep(10);
        }
        boolean ok=!stopped && queued==180 && rendered>=170 && updates>=160 && peakHead>=285000;
        log("%s software queued=%d rendered=%d texture=%d late=%d audio_frames=%d ts_samples=%d first_head_ms=%.1f elapsed_ms=%.1f",
            ok?"PASS":"INCOMPLETE",queued,rendered,updates,late,peakHead,timestamps,
            firstHeadNs==0?-1:(firstHeadNs-playNs)/1e6,(System.nanoTime()-playNs)/1e6);
    }
}
