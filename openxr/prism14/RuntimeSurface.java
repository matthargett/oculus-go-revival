// SPDX-License-Identifier: GPL-3.0-only
package org.gorevival.openxr;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.util.Log;

/** This class is packaged with the runtime. It never needs a client class. */
public final class RuntimeSurface implements Runnable, SurfaceHolder.Callback,
        Application.ActivityLifecycleCallbacks {
    private final Activity owner;
    private volatile Surface current;
    private volatile boolean closed;
    private SurfaceView view;
    private boolean registered;
    private boolean active;
    private View decor;
    private int originalUi;

    public RuntimeSurface(Activity activity) {
        owner=activity;
        owner.runOnUiThread(this);
    }

    // The native render thread must never wait for the activity's main
    // looper. NativeActivity may be waiting for a native event in turn.
    public Surface surface() { return closed ? null : current; }

    public void close() {
        closed=true;
        current=null;
        owner.runOnUiThread(this);
    }

    private static final int UI=View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
        View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
        View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
        View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;

    @Override public void run() {
        if (closed || owner.isDestroyed() || owner.isFinishing()) {
            closed=true;
            detach();
            return;
        }
        if (view!=null) return;
        try {
            owner.getApplication().registerActivityLifecycleCallbacks(this);
            registered=true;
            decor=owner.getWindow().getDecorView();
            originalUi=decor.getSystemUiVisibility();
            decor.setSystemUiVisibility(originalUi|UI);
            view=new SurfaceView(owner);
            view.setZOrderOnTop(true);
            view.setFocusable(false);
            view.setClickable(false);
            view.getHolder().addCallback(this);
            // Creation can also happen after the first resumed callback.
            // Surface availability is still required below.
            active=true;
            owner.addContentView(view,new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,ViewGroup.LayoutParams.MATCH_PARENT));
        } catch (RuntimeException ex) {
            Log.e("PacificXR","Cannot attach activity child surface",ex);
            closed=true;
            detach();
        }
    }

    private void detach() {
        current=null;
        if (registered) {
            owner.getApplication().unregisterActivityLifecycleCallbacks(this);
            registered=false;
        }
        if (view!=null) {
            view.getHolder().removeCallback(this);
            if (view.getParent() instanceof ViewGroup)
                ((ViewGroup)view.getParent()).removeView(view);
            view=null;
        }
        if (decor!=null && !owner.isDestroyed() &&
                decor.getSystemUiVisibility()==(originalUi|UI))
            decor.setSystemUiVisibility(originalUi);
        decor=null;
    }

    private void update() {
        if (view==null || closed || !active) { current=null; return; }
        Surface s=view.getHolder().getSurface();
        current=s!=null && s.isValid() ? s : null;
    }
    @Override public void surfaceCreated(SurfaceHolder h) { update(); }
    @Override public void surfaceChanged(SurfaceHolder h,int format,int w,int height) { update(); }
    @Override public void surfaceDestroyed(SurfaceHolder h) { current=null; }
    @Override public void onActivityPaused(Activity a) {
        if (a==owner) { active=false; current=null; }
    }
    @Override public void onActivityResumed(Activity a) {
        if (a==owner) { active=true; update(); }
    }
    @Override public void onActivityDestroyed(Activity a) {
        if (a==owner) { closed=true; detach(); }
    }
    @Override public void onActivityCreated(Activity a,Bundle b) {}
    @Override public void onActivityStarted(Activity a) {}
    @Override public void onActivityStopped(Activity a) { onActivityPaused(a); }
    @Override public void onActivitySaveInstanceState(Activity a,Bundle b) {}
}
