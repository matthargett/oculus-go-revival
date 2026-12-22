// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;
import java.io.*;

public final class Main extends Activity implements SampleServer.Events {
    private final StringBuilder report = new StringBuilder();
    private final SampleServer server = new SampleServer(this);
    private String sample;
    private boolean nativeAudio;
    public OutputStream mediaSink(OutputStream out,boolean sloths,long limitMs) {
        return nativeAudio?new NativeAudio(out,sloths,limitMs):out;
    }
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView status = new TextView(this);
        status.setText("Opening offline WebXR samples…");
        setContentView(status);
        sample = getIntent().getStringExtra("sample");
        if (sample == null) sample = "probe.html";
        if (!SampleServer.safe(sample) || !sample.endsWith(".html")) {log("invalid page");return;}
        if (getIntent().getBooleanExtra("everest",false))
            server.everest=new File("/data/local/tmp/apks/everest.mp4");
        server.benchmarkOnly=getIntent().getBooleanExtra("benchmarkOnly",false);
        server.substitute=getIntent().getBooleanExtra("substitute",false);
        server.originalMedia=getIntent().getBooleanExtra("originalMedia",false);
        if(server.originalMedia){
            nativeAudio=getIntent().getBooleanExtra("nativeAudio",false);
            server.compactMedia=getIntent().getBooleanExtra("compactMedia",false);
            server.packetMedia=getIntent().getBooleanExtra("packetMedia",false);
            server.referenceMedia=getIntent().getBooleanExtra("referenceMedia",false);
            server.mediaThreads=getIntent().getIntExtra("mediaThreads",3);
            if(server.mediaThreads<1||server.mediaThreads>4){log("invalid mediaThreads");return;}
            if(server.everest==null){log("originalMedia requires everest");return;}
            try {System.loadLibrary("originalstream");}
            catch(UnsatisfiedLinkError e){log("original media library unavailable");return;}
            server.fullDigest=getIntent().getStringExtra("slothsSha256");
        }
        new Thread(() -> {
            try {
                server.run(new File("/data/local/tmp/apks/samples.zip"));
                log("stopped");
            } catch (Exception e) { log("server:"+e); }
        },"SampleServer").start();
    }
    @Override public void onDestroy() {
        server.stopped=true;
        super.onDestroy();
    }
    public long length(String name) throws IOException {
        try (android.content.res.AssetFileDescriptor fd=getAssets().openFd(name)) {
            return fd.getLength();
        }
    }
    private void reportCodecs() {
        try {
            for (MediaCodecInfo c:new MediaCodecList(MediaCodecList.ALL_CODECS).getCodecInfos()) {
                if (c.isEncoder()) continue;
                for (String mime:c.getSupportedTypes()) {
                    if (!mime.equals("video/x-vnd.on2.vp9") && !mime.equals("video/avc")
                            && !mime.equals("audio/mp4a-latm") && !mime.equals("audio/opus")) continue;
                    try {
                        MediaCodecInfo.CodecCapabilities caps=c.getCapabilitiesForType(mime);
                        MediaCodecInfo.VideoCapabilities v=caps.getVideoCapabilities();
                        boolean profile0=false;
                        for (MediaCodecInfo.CodecProfileLevel p:caps.profileLevels)
                            if (p.profile==MediaCodecInfo.CodecProfileLevel.VP9Profile0) profile0=true;
                        log("decoder:"+mime+" "+c.getName()+" hw="+c.isHardwareAccelerated()+
                            " vendor="+c.isVendor()+" software="+c.isSoftwareOnly()+
                            (mime.endsWith("vp9")?" profile0="+profile0:"")+
                            (v==null?"":" 1440sq30="+v.areSizeAndRateSupported(1440,1440,30)+
                            " 4300sq30="+v.areSizeAndRateSupported(4300,4300,30)));
                    } catch (RuntimeException e) {log("decoder:"+c.getName()+" "+e);}
                }
            }
        } catch (RuntimeException e) {log("decoders:"+e);}
    }
    public InputStream asset(String name) throws IOException {return getAssets().open(name);}
    public synchronized void log(String value) {
        if (report.length()<32768) report.append("XRSAMPLE ").append(value).append('\n');
        if (!value.startsWith("root:")) Log.i("PacificSample",value);
    }
    @Override public synchronized void dump(String prefix, FileDescriptor fd,PrintWriter out,String[] args) {
        out.print(report);
    }
    public void ready(String base) {
        log("root:"+base);
        if (server.everest!=null) new Thread(this::reportCodecs,"CodecInventory").start();
        runOnUiThread(() -> {
            if (server.stopped || getIntent().getBooleanExtra("serveOnly",false)) return;
            try {
                Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(base+sample));
                intent.setClassName("org.chromium.chrome","com.google.android.apps.chrome.Main");
                startActivity(intent);
            } catch (RuntimeException e) {log("launch:"+e);}
        });
    }
}
