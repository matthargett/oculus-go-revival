// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.cinema14;

import android.graphics.Color;
import android.view.Display;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.ViewGroup;

// The video buffer is submitted directly to a child SurfaceFlinger layer.
// No per-frame UI transform, texture update, canvas copy or screenshot.
final class DirectMovie extends ViewGroup implements SurfaceHolder.Callback {
    final Cinema activity;
    final SurfaceView layer;
    FrameReport.Layout bounds;
    private Thread worker;
    DirectMovie(Cinema activity) {
        super(activity);
        this.activity=activity;
        setBackgroundColor(Color.BLACK);
        layer=new SurfaceView(activity);
        layer.getHolder().addCallback(this);
        addView(layer);
    }
    @Override protected void onMeasure(int ws,int hs) {
        int w=MeasureSpec.getSize(ws), h=MeasureSpec.getSize(hs);
        setMeasuredDimension(w,h);
        bounds=new FrameReport.Layout(w,h,activity.getIntent().getBooleanExtra("aligned_clip",false));
        layer.measure(MeasureSpec.makeMeasureSpec(bounds.width,MeasureSpec.EXACTLY),
                      MeasureSpec.makeMeasureSpec(bounds.height,MeasureSpec.EXACTLY));
    }
    @Override protected void onLayout(boolean changed,int l,int t,int r,int b) {
        layer.layout(bounds.x,bounds.y,bounds.x+bounds.width,bounds.y+bounds.height);
    }
    @Override public void surfaceCreated(SurfaceHolder holder) {}
    @Override public void surfaceChanged(SurfaceHolder holder,int format,int w,int h) {
        if (activity.stopped || w<=0 || h<=0 || !holder.getSurface().isValid()) return;
        Display d=activity.getWindowManager().getDefaultDisplay();
        Cinema.log("direct window=%dx%d surface=%dx%d origin=%d,%d rotation_request=%d display_rotation=%d app_hz=%.2f mode_hz=%.2f source_fps=30",
            getWidth(),getHeight(),w,h,bounds.x,bounds.y,bounds.rotation,
            d.getRotation(),d.getRefreshRate(),d.getMode().getRefreshRate());
        if (worker==null) worker=activity.launchMovie(holder.getSurface(),bounds.rotation);
        else if (bounds.rotation!=activity.surfaceRotation) {
            Cinema.log("cancelled orientation change");
            activity.stopped=true;
            worker.interrupt();
        }
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        // SurfaceView owns this Surface. The playback worker is its only
        // producer and all codec callbacks use a separate HandlerThread.
        // Nothing on the worker waits for the UI thread.
        if (worker==null) return;
        activity.stopped=true;
        worker.interrupt();
        boolean interrupted=false;
        while (worker.isAlive()) {
            try { worker.join(); }
            catch (InterruptedException e) { interrupted=true; }
        }
        if (interrupted) Thread.currentThread().interrupt();
    }
}
