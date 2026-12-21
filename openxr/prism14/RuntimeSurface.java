// SPDX-License-Identifier: GPL-3.0-only
package org.gorevival.openxr;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;
import android.view.Surface;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.util.Log;

/** This class is packaged with the runtime. It never needs a client class. */
public final class RuntimeSurface implements Runnable, SurfaceHolder.Callback,
        Application.ActivityLifecycleCallbacks, View.OnKeyListener, View.OnFocusChangeListener,
        View.OnTouchListener {
    private final Activity owner;
    private volatile Surface current;
    private volatile boolean closed;
    private SurfaceView view;
    private boolean registered;
    private boolean active;
    private View decor;
    private int originalUi;

    // This hook is activated only by the opt-in test build. Preserve both
    // edges of a short tap across xrSyncActions calls, without creating
    // an input device, a controller pose or extra repeats.
    private volatile boolean keyTest;
    private int pending, held;
    private boolean delivered;

    public void enableKeyTest() {
        keyTest=true;
        owner.runOnUiThread(this);
    }

    private void armKeys() {
        if (!keyTest || view==null || !active) return;
        view.setFocusableInTouchMode(true);
        view.setOnKeyListener(this);
        view.setOnTouchListener(this);
        view.setOnFocusChangeListener(this);
        Log.i("PacificXR","XR_KEY_TEST armed="+view.requestFocus());
    }

    private synchronized void resetKeys() {
        pending=held=0;
        delivered=false;
    }

    @Override public void onFocusChange(View v, boolean focused) {
        if (!focused) resetKeys();
    }

    @Override public synchronized boolean onKey(View v, int code, KeyEvent ev) {
        int bit;
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_CENTER: bit=1; break;
            case KeyEvent.KEYCODE_BUTTON_A: bit=2; break;
            case KeyEvent.KEYCODE_ENTER: bit=4; break;
            default: return false;
        }
        if (closed || !keyTest || !active || !owner.hasWindowFocus()) return false;
        if (ev.isCanceled()) { resetKeys();return true; }
        if (ev.getAction()==KeyEvent.ACTION_DOWN) return updateSelect(bit,true);
        if (ev.getAction()==KeyEvent.ACTION_UP) return updateSelect(bit,false);
        return false;
    }

    // Chrome can forward key events to the browser window before the
    // XR activity receives them. A focused surface tap exercises the
    // same action state without depending on keyboard focus.
    @Override public synchronized boolean onTouch(View view, MotionEvent ev) {
        if (closed || !keyTest || !active || !owner.hasWindowFocus()) return false;
        switch (ev.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: return updateSelect(8,true);
            case MotionEvent.ACTION_UP: return updateSelect(8,false);
            case MotionEvent.ACTION_CANCEL: resetKeys();break;
            default: break;
        }
        return true;
    }

    private boolean updateSelect(int bit, boolean pressed) {
        int before=held;
        if (pressed) held|=bit;
        else held&=~bit;
        if ((before==0)!=(held==0)) {
            if (pending==16) resetKeys();
            else ++pending;
        }
        return true;
    }

    public synchronized boolean pollSelect() {
        if (closed || !keyTest || !owner.hasWindowFocus()) resetKeys();
        if (pending>0) {
            --pending;
            delivered=!delivered;
            Log.i("PacificXR","XR_KEY_TEST select="+delivered);
        }
        return delivered;
    }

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
        if (view!=null) { armKeys();return; }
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
            armKeys();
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
        if (a==owner) { active=false; current=null; resetKeys(); }
    }
    @Override public void onActivityResumed(Activity a) {
        if (a==owner) { active=true; update(); armKeys(); }
    }
    @Override public void onActivityDestroyed(Activity a) {
        if (a==owner) { closed=true; detach(); }
    }
    @Override public void onActivityCreated(Activity a,Bundle b) {}
    @Override public void onActivityStarted(Activity a) {}
    @Override public void onActivityStopped(Activity a) { onActivityPaused(a); }
    @Override public void onActivitySaveInstanceState(Activity a,Bundle b) {}
}
