package org.chromium.components.webxr;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.os.Messenger;

// Stand-in for the browser process. The producer in :gpu is independent
// from the Activity and the single thread that owns the XR context.
final class XrSessionCoordinator implements ServiceConnection {
    private final XrHostActivity activity;
    private static XrSessionCoordinator active;
    private Thread worker;
    static Messenger gpu;

    private XrSessionCoordinator(XrHostActivity activity) { this.activity = activity; }
    static boolean hasActiveSession() { return true; }
    static void endActiveSession() {
        if (active == null) return;
        XrSessionCoordinator current = active;
        if (current.worker != null) {
            // Release VrApi receivers before Android tears down the Activity.
            stopSession();
            current.worker.interrupt(); // wake any pending producer wait
            try {
                current.worker.join(750);
                if (current.worker.isAlive()) {
                    android.util.Log.e("PacificTest", "XR shutdown timed out");
                    return;
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return;
            }
        }
        current.disconnect();
    }

    static native void stopSession();
    static native void prepareSession();
    static native void render(XrHostActivity activity, Context application);

    private void disconnect() {
        if (active != this) return;
        activity.unbindService(this);
        active = null;
        gpu = null;
    }

    @Override public void onServiceConnected(ComponentName name, IBinder binder) {
        if (active != this || worker != null) return;
        gpu = new Messenger(binder);
        prepareSession();
        worker = new Thread(() -> {
            try {
                render(activity, activity.getApplicationContext());
            } finally {
                activity.runOnUiThread(() -> {
                    disconnect();
                    if (!activity.isFinishing()) activity.finish();
                });
            }
        }, "Go XR test");
        worker.start();
    }

    @Override public void onServiceDisconnected(ComponentName name) {
        if (active == this && worker != null) stopSession();
    }

    static boolean onXrHostActivityReady(final XrHostActivity activity) {
        if (active != null) return false;
        System.loadLibrary("hostcheck");
        active = new XrSessionCoordinator(activity);
        if (!activity.bindService(new Intent(activity, GpuProducer.class), active,
                                  Context.BIND_AUTO_CREATE)) {
            active = null;
            activity.finish();
            return false;
        }
        return true;
    }
}
