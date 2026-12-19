package org.gorevival.launcher;

import android.app.NativeActivity;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.util.Log;
import android.view.InputDevice;
import android.view.WindowManager;
import java.nio.ByteBuffer;

public final class LauncherActivity extends NativeActivity {
    private static final ComponentName[] APPS = {
        new ComponentName("org.gorevival.cinema", "org.gorevival.cinema.CinemaActivity"),
        new ComponentName("org.gorevival.prism", "android.app.NativeActivity"),
        new ComponentName("org.gorevival.prism.gles", "android.app.NativeActivity"),
        new ComponentName("org.gorevival.prism.dawn", "android.app.NativeActivity")
    };
    static {
        System.loadLibrary("vrapi");
        System.loadLibrary("launcher");
    }
    private volatile int generation;
    private volatile PadLink link;

    public int padBanner() {
        PadLink current = link;
        return current == null ? 0 : current.banner();
    }

    public void connectPad() {
        runOnUiThread(() -> {
            if (!hasWindowFocus() || padBanner() != 0) return;
            link = new PadLink();
            link.start(this);
        });
    }

    @Override protected void onPause() {
        if (link != null) link.finish(0);
        link = null;
        super.onPause();
    }

    @Override protected void onCreate(Bundle state) {
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        super.onCreate(state);
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        generation++;
    }

    // Native glue thread. Only query PackageManager at entry and on an explicit refresh.
    public int generation() { return generation; }
    public int catalog() {
        int mask = getIntent().getBooleanExtra("dwell", false) ? 16 : 0;
        for (int i = 0; i < APPS.length; i++) {
            try {
                ActivityInfo a = getPackageManager().getActivityInfo(APPS[i], 0);
                if (a.exported && a.enabled && a.applicationInfo.enabled) mask |= 1 << i;
            } catch (PackageManager.NameNotFoundException ignored) {}
        }
        Log.i("GoVR", "Launcher catalog " + mask);
        return mask;
    }

    public boolean launch(int i) {
        if (i < 0 || i >= APPS.length) return false;
        try {
            startActivity(Intent.makeMainActivity(APPS[i]).addFlags(
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED));
            return true;
        } catch (RuntimeException e) {
            Log.w("GoVR", "Cannot open " + APPS[i], e);
            return false;
        }
    }

    // The service can create a buttons-only pad with the same name.
    // Do not reinterpret a regular controller's right stick as a quaternion.
    public int padProfile(int deviceId) {
        InputDevice d = InputDevice.getDevice(deviceId);
        if (d == null) return -1;
        String n = d.getName();
        int profile = "Go Sony DS4".equals(n) || "Go Sony DualSense".equals(n)
            || "Go Sony test".equals(n) ? 16 : 0;
        if (d.getMotionRange(android.view.MotionEvent.AXIS_RX) != null) profile |= 1;
        if (d.getMotionRange(android.view.MotionEvent.AXIS_RY) != null) profile |= 2;
        if (d.getMotionRange(android.view.MotionEvent.AXIS_RUDDER) != null) profile |= 4;
        if (d.getMotionRange(android.view.MotionEvent.AXIS_WHEEL) != null) profile |= 8;
        return profile;
    }

    public void paint(int id, int width, int height, ByteBuffer buffer) {
        Art.draw(id, width, height, buffer);
    }
}
