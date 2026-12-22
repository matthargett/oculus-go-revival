// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.shared;

import android.app.Activity;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

public final class Probe extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("shared"); }
    private static native void test(Surface surface, boolean continuous);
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
        String mode = getIntent().getStringExtra("mode");
        if (!"continuous".equals(mode) && !"demand".equals(mode)) return;
        started = true;
        Surface surface = h.getSurface();
        new Thread(() -> test(surface, "continuous".equals(mode)), "shared-wsi").start();
    }
}
