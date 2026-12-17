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

    public boolean sony(int deviceId) {
        InputDevice d = InputDevice.getDevice(deviceId);
        if (d == null) return false;
        String n = d.getName();
        return "Go Sony DS4".equals(n) || "Go Sony DualSense".equals(n) || "Go Sony test".equals(n);
    }

    public void paint(int id, int width, int height, ByteBuffer buffer) {
        Art.draw(id, width, height, buffer);
    }
}
