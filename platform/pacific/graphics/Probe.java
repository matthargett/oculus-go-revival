// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.cap;

import android.app.Activity;
import android.os.Bundle;
import android.util.Base64;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.zip.GZIPOutputStream;

public final class Probe extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("inventory"); }
    private static native String collect(Surface window, int section);
    private boolean started;

    @Override public void onCreate(Bundle b) {
        super.onCreate(b);
        SurfaceView view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        setContentView(view);
    }
    @Override public void surfaceCreated(SurfaceHolder h) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) {}
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int height) {
        if (started || w <= 0 || height <= 0) return;
        started = true;
        Surface window = h.getSurface();
        new Thread(() -> {
            Log.i("GoCapabilities", "CAPBEGIN 1");
            for (int stage = 0; stage < 3; ++stage) {
                String result = collect(window, stage);
                ByteArrayOutputStream data = new ByteArrayOutputStream();
                try (GZIPOutputStream gzip = new GZIPOutputStream(data)) {
                    gzip.write(result.getBytes(StandardCharsets.UTF_8));
                } catch (IOException e) {
                    throw new IllegalStateException(e);
                }
                String line = Base64.encodeToString(data.toByteArray(), Base64.NO_WRAP);
                int count = (line.length() + 1799) / 1800;
                for (int i = 0; i < count; ++i) {
                    Log.i("GoCapabilities", "CAPDATA " + stage + " " + i + " " + count + " " +
                          line.substring(i * 1800, Math.min(i * 1800 + 1800, line.length())));
                }
            }
            Log.i("GoCapabilities", "CAPDONE 1");
        }, "graphics-probe").start();
    }
}
