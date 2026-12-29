package org.gorevival.padcheck;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.hardware.input.InputManager;
import android.os.Bundle;
import android.os.Vibrator;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import java.io.FileDescriptor;
import java.io.PrintWriter;
import java.util.Locale;
import java.util.TreeMap;

// Handles this bridge's named gamepads, and the controller models that
// input/padsim plays, real or simulated. Vibration uses InputDevice, never
// the default vibrator. A synthetic device has no physical motors.
public final class MainActivity extends Activity
        implements SensorEventListener, InputManager.InputDeviceListener {
    // Vendor and product of the controllers padsim can play.
    private static final int[] PADS = {
        0x054c05c4, 0x054c09cc, 0x054c0ce6, 0x054c0df2, 0x045e0b13, 0x045e02fd, 0x045e0b12,
        0x28de1302, 0x28de1303, 0x28de1304, 0x28de1305,
    };
    private String device = "Waiting for Go Sony gamepad", key = "";
    private int frames, pulses;
    private boolean fixture, haptics, bridge = true;
    private float x, y, z, w = 1;
    private View display;
    private final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
    // Lowest and highest value seen per joystick axis, and per axis of the
    // controller's accelerometer (0 to 2) and gyroscope (3 to 5).
    private final TreeMap<Integer, float[]> axes = new TreeMap<>();
    private final float[][] motion = new float[6][];
    private final int[] samples = new int[2];
    private SensorManager sensors;
    private int sensorDevice = -1, listening;
    private String sensorNote = "";
    private long logged;

    private static void widen(float[] range, float value) {
        range[0] = Math.min(range[0], value);
        range[1] = Math.max(range[1], value);
    }

    private String ranges() {
        StringBuilder text = new StringBuilder();
        for (java.util.Map.Entry<Integer, float[]> axis : axes.entrySet())
            text.append(String.format(Locale.US, " %s[%.2f,%.2f]",
                MotionEvent.axisToString(axis.getKey()).replace("AXIS_", ""),
                axis.getValue()[0], axis.getValue()[1]));
        text.append(" sensors=").append(listening).append(sensorNote);
        for (int i = 0; i < 6; i++) {
            if (motion[i] == null) continue;
            text.append(String.format(Locale.US, " %s%c[%.2f,%.2f]", i < 3 ? "accel" : "gyro",
                "xyz".charAt(i % 3), motion[i][0], motion[i][1]));
        }
        return text + " samples=" + samples[0] + "," + samples[1];
    }

    private String status() {
        if (!bridge) return device + "   " + key;
        return String.format(Locale.US,
            "%s   q=(%.3f, %.3f, %.3f, %.3f)   %s", device, x, y, z, w, key);
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        display = new View(this) {
            @Override protected void onDraw(Canvas c) {
                c.drawColor(Color.rgb(16, 28, 38));
                float width = getWidth(), height = getHeight();
                float radius = 0.29f * Math.min(width, height);
                float cx = width / 2, cy = height / 2;
                pen.setTextSize(Math.min(0.024f * width, 0.05f * height));
                pen.setTextAlign(Paint.Align.CENTER);
                pen.setStyle(Paint.Style.FILL);
                pen.setColor(Color.WHITE);
                c.drawText(status(), cx, height * 0.1f, pen);
                if (!bridge) {
                    // The read-out is long; logcat and dumpsys carry it in full.
                    pen.setTextSize(pen.getTextSize() / 2);
                    c.drawText(ranges(), cx, height * 0.16f, pen);
                    pen.setTextSize(pen.getTextSize() * 2);
                }
                c.drawText("Click touchpad to center. Press Cross to check button A.", cx, height * 0.94f, pen);
                pen.setStyle(Paint.Style.STROKE);
                pen.setStrokeWidth(3);
                pen.setColor(Color.rgb(81, 111, 124));
                c.drawCircle(cx, cy, radius, pen);
                c.drawLine(cx - radius, cy, cx + radius, cy, pen);
                c.drawLine(cx, cy - radius, cx, cy + radius, pen);
                // Orthographic projection of the rotated forward (-Z) ray.
                float px = cx - 2 * radius * (x*z + y*w);
                float py = cy - 2 * radius * (y*z - x*w);
                pen.setColor(2 * (x*x + y*y) <= 1 ? 0xff78edbb : 0xffffbd66);
                pen.setStyle(Paint.Style.FILL);
                c.drawCircle(px, py, radius * 0.06f, pen);
            }
        };
        setContentView(display);
    }

    @Override protected void onResume() {
        super.onResume();
        InputManager manager = (InputManager) getSystemService(INPUT_SERVICE);
        manager.registerInputDeviceListener(this, null);
        for (int id : manager.getInputDeviceIds()) onInputDeviceAdded(id);
    }

    @Override protected void onPause() {
        ((InputManager) getSystemService(INPUT_SERVICE)).unregisterInputDeviceListener(this);
        listen(null);
        super.onPause();
    }

    private static boolean known(InputDevice d) {
        int id = d.getVendorId() << 16 | d.getProductId();
        for (int pad : PADS) if (pad == id) return true;
        return false;
    }

    // Android delivers nothing from a controller's motion sensors until a
    // listener asks for them, so asking is part of the check.
    private void listen(InputDevice d) {
        if (sensors != null) sensors.unregisterListener(this);
        sensors = null;
        sensorDevice = d == null ? -1 : d.getId();
        listening = 0;
        sensorNote = "";
        if (d == null) return;
        try {
            // InputDevice.getSensorManager() is API 31; this file builds against 25.
            sensors = (SensorManager) InputDevice.class.getMethod("getSensorManager").invoke(d);
            for (int type : new int[] {Sensor.TYPE_ACCELEROMETER, Sensor.TYPE_GYROSCOPE}) {
                Sensor sensor = sensors.getDefaultSensor(type);
                if (sensor != null
                        && sensors.registerListener(this, sensor, SensorManager.SENSOR_DELAY_GAME))
                    listening++;
            }
        } catch (ReflectiveOperationException | RuntimeException e) {
            sensorNote = "(" + e.getClass().getSimpleName() + ")";
        }
        Log.i("PadCheck", d.getName() + " sensors=" + listening + sensorNote);
    }

    @Override public void onInputDeviceAdded(int id) {
        InputDevice d = InputDevice.getDevice(id);
        if (d != null && d.supportsSource(InputDevice.SOURCE_JOYSTICK) && known(d)
                && id != sensorDevice) listen(d);
    }

    @Override public void onInputDeviceRemoved(int id) {
        if (id == sensorDevice) listen(null);
    }

    @Override public void onInputDeviceChanged(int id) {}

    @Override public void onSensorChanged(SensorEvent e) {
        int kind = e.sensor.getType() == Sensor.TYPE_ACCELEROMETER ? 0 : 1;
        samples[kind]++;
        for (int i = 0; i < 3 && i < e.values.length; i++) {
            float[] range = motion[3 * kind + i];
            if (range == null) range = motion[3 * kind + i] = new float[] {e.values[i], e.values[i]};
            widen(range, e.values[i]);
        }
        // One line a second is enough to follow a scripted motion in logcat.
        if (e.timestamp - logged >= 1000000000L) {
            logged = e.timestamp;
            Log.i("PadCheck", device + ranges());
            display.invalidate();
        }
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

    private boolean accept(InputDevice d) {
        if (d == null || !d.supportsSource(InputDevice.SOURCE_JOYSTICK)) return false;
        String name = d.getName();
        boolean named = name.equals("Go Sony test") || name.equals("Go Sony DS4")
                || name.equals("Go Sony DualSense");
        if (!named && !known(d)) return false;
        // Only now: an event of some other joystick must not change what
        // is shown for the pad under test.
        bridge = named;
        device = name;
        haptics = d.getVibrator().hasVibrator();
        return true;
    }

    private void pulse(InputDevice d) {
        if (!haptics) return;
        Vibrator v = d.getVibrator();
        v.vibrate(90);
        pulses++;
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        InputDevice d = e.getDevice();
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || !accept(d))
            return super.dispatchGenericMotionEvent(e);
        frames++;
        for (InputDevice.MotionRange range : d.getMotionRanges()) {
            if (!range.isFromSource(InputDevice.SOURCE_JOYSTICK)) continue;
            int axis = range.getAxis();
            float[] seen = axes.get(axis);
            if (seen == null) axes.put(axis, seen = new float[] {0, 0});
            // A batched event carries earlier samples, and the extremes may be there.
            for (int h = 0; h < e.getHistorySize(); h++)
                widen(seen, e.getHistoricalAxisValue(axis, h));
            widen(seen, e.getAxisValue(axis));
        }
        x = e.getAxisValue(MotionEvent.AXIS_RX);
        y = e.getAxisValue(MotionEvent.AXIS_RY);
        z = e.getAxisValue(MotionEvent.AXIS_RUDDER);
        w = e.getAxisValue(MotionEvent.AXIS_WHEEL);
        if (device.equals("Go Sony test") && !fixture && Math.abs(x - .5f) < .001f
                && Math.abs(y + .5f) < .001f && Math.abs(z - .5f) < .001f && Math.abs(w - .5f) < .001f) {
            fixture = true;
            pulse(d);
        }
        display.invalidate();
        return true;
    }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        if (!accept(e.getDevice())) return super.dispatchKeyEvent(e);
        key = KeyEvent.keyCodeToString(e.getKeyCode()).replace("KEYCODE_BUTTON_", "");
        if (e.getAction() == KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0
                && e.getKeyCode() == KeyEvent.KEYCODE_BUTTON_A) pulse(e.getDevice());
        display.invalidate();
        return true;
    }

    @Override public void dump(String prefix, FileDescriptor fd, PrintWriter writer, String[] args) {
        writer.println(prefix + "PadCheck frames=" + frames + " fixture=" + fixture
                + " vibrator=" + haptics + " requests=" + pulses + " " + status());
        writer.println(prefix + "PadCheck ranges" + ranges());
    }
}
