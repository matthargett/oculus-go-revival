// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.media14;
import android.app.Activity;
import android.content.res.AssetFileDescriptor;
import android.media.MediaPlayer;
import android.os.Bundle;
import android.system.Os;
import android.util.Log;
import java.io.File;

public final class Player extends Activity {
    static final String TAG="PacificPlayer";
    public void onCreate(Bundle state) {
        super.onCreate(state);
        new Thread(new Runnable() {
            public void run() {
                try { test(); }
                catch (Throwable t) { Log.e(TAG,"FAIL",t); }
                finally { finish(); }
            }
        }).start();
    }
    void test() throws Exception {
        if (!Os.uname().release.equals("4.4.302-pacific") || new File("/dev/snd").exists() ||
            !new File("/odm/lib/hw/audio.primary.default.so").isFile()) throw new IllegalStateException("wrong guest");
        Log.i(TAG,"START uid="+Os.getuid());
        MediaPlayer p=new MediaPlayer();
        try (AssetFileDescriptor a=getAssets().openFd("tone.m4a")) {
            p.setDataSource(a.getFileDescriptor(),a.getStartOffset(),a.getLength());
            p.prepare();
            int duration=p.getDuration(),max=0;
            p.start();
            long start=System.nanoTime();
            do {
                Thread.sleep(50);
                max=Math.max(max,p.getCurrentPosition());
            } while (p.isPlaying() && System.nanoTime()-start<4000000000L);
            boolean pass=duration>=970 && duration<=1050 && max>=800 && !p.isPlaying();
            Log.i(TAG,(pass?"PASS":"FAIL")+" duration_ms="+duration+" max_position_ms="+max+
                  " playing="+p.isPlaying()+" elapsed_ns="+(System.nanoTime()-start));
        } finally { p.release(); }
    }
}
