package org.gorevival.launcher;

import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothClass;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothProfile;
import android.os.Handler;
import android.os.SystemClock;
import android.util.Log;
import java.util.ArrayList;

/** Foreground-only API 25 HID host request. Never scans, removes or accepts bonds. */
final class PadLink implements BluetoothProfile.ServiceListener, Runnable {
    private static final int HID_HOST = 4;
    private final Handler handler = new Handler();
    private final BluetoothAdapter adapter = BluetoothAdapter.getDefaultAdapter();
    private final ArrayList<BluetoothDevice> pads = new ArrayList<>();
    private BluetoothProfile proxy;
    private int index;
    private long deadline;
    private boolean ended;
    private volatile int banner;

    int banner() { return banner; }

    void start(Activity activity) {
        if (ended || banner != 0) return;
        try {
            if (adapter == null || !adapter.isEnabled()) { finish(15); return; }
            for (BluetoothDevice pad : adapter.getBondedDevices()) {
                BluetoothClass cls = pad.getBluetoothClass();
                String name = pad.getName();
                if (cls != null && cls.getDeviceClass() == 0x0508 &&
                    ("Wireless Controller".equals(name) || "DualSense Wireless Controller".equals(name) ||
                     "DualSense Edge Wireless Controller".equals(name))) pads.add(pad);
            }
            if (pads.isEmpty()) { finish(15); return; }
            banner = 13;
            deadline = SystemClock.elapsedRealtime() + 36000;
            if (!adapter.getProfileProxy(activity, this, HID_HOST)) { finish(15); return; }
            handler.postDelayed(this, 4000);
        } catch (RuntimeException e) { finish(15); }
    }

    @Override public void onServiceConnected(int id, BluetoothProfile service) {
        if (ended) { adapter.closeProfileProxy(id, service); return; }
        proxy = service;
        handler.removeCallbacks(this);
        run();
    }

    @Override public void onServiceDisconnected(int id) {
        proxy = null;
        if (!ended) finish(15);
    }

    @Override public void run() {
        if (ended) return;
        if (proxy == null || SystemClock.elapsedRealtime() > deadline) { finish(15); return; }
        try {
            for (BluetoothDevice pad : pads) {
                if (proxy.getConnectionState(pad) == BluetoothProfile.STATE_CONNECTED) {
                    finish(14);
                    return;
                }
            }
            BluetoothDevice next = pads.get(index++ % pads.size());
            if (proxy.getConnectionState(next) == BluetoothProfile.STATE_DISCONNECTED) {
                // BluetoothInputDevice.connect is hidden on the Go's Android release.
                Object accepted = proxy.getClass().getMethod("connect", BluetoothDevice.class)
                    .invoke(proxy, next);
                Log.i("GoVR", "Saved gamepad HID request queued=" + accepted);
            }
            handler.postDelayed(this, 5500);
        } catch (ReflectiveOperationException | RuntimeException e) { finish(15); }
    }

    void finish(int result) {
        ended = true;
        handler.removeCallbacksAndMessages(null);
        if (proxy != null) {
            adapter.closeProfileProxy(HID_HOST, proxy);
            proxy = null;
        }
        banner = result;
        if (result != 0) {
            Log.i("GoVR", result == 14 ? "Saved gamepad connected" : "Saved gamepad unavailable");
            handler.postDelayed(() -> banner = 0, 3000);
        }
    }
}
