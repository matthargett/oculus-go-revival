#pragma once
#include <algorithm>
#include <cmath>

// Orientation from input/GAMEPAD.md. A stationary joystick can stop
// producing events indefinitely. Do not infer disconnect from silence.
struct SonyAim {
    int device = -1;
    float x = 0, y = 0, originX = 0, originY = 0;
    float anchorX = 0, anchorY = 0;
    bool active = false, centered = false, locked = false;
    double unlock = 0, last = 0;

    // The bridge resets to identity when the pad is clicked. The
    // corresponding motion sample may be coalesced before delivery.
    void recenter(int id) {
        *this = {};
        device = id;
        centered = active = true;
    }

    void navigate(double now) {
        active = false;
        locked = true;
        unlock = now + .55;
        anchorX = x;
        anchorY = y;
    }

    bool sample(int id, float qx, float qy, float qz, float qw, double now) {
        // Do not let two connected controllers steal focus on each sample.
        // The second controller can take over with a touchpad click.
        if (device >= 0 && device != id) return false;
        float n = qx*qx + qy*qy + qz*qz + qw*qw;
        if (!(n > .65f && n < 1.35f)) return false;
        const float dx = -2*(qx*qz + qy*qw), dy = 2*(qx*qw - qy*qz);
        const float forward = n - 2*(qx*qx + qy*qy);
        float yaw = atan2f(dx, forward), pitch = atan2f(dy, hypotf(dx, forward));
        // Align the first pose with the menu, even when the service has
        // been running for a while. Pad click sends a fresh identity.
        bool reset = qx == 0 && qy == 0 && qz == 0 && fabsf(qw) > .99f;
        if (!centered || reset) {
            originX = yaw;
            originY = pitch;
            device = id;
            centered = true;
            x = y = 0;
        }
        // Smooth rapid samples without adding lag after a Bluetooth pause.
        float nextX = remainderf(yaw - originX, 6.283185307f);
        float nextY = pitch - originY;
        float gain = std::clamp(float(now - last) * 70.f, .12f, 1.f);
        x += (nextX - x) * gain;
        y += (nextY - y) * gain;
        last = now;
        if (now < unlock) {
            anchorX = x;
            anchorY = y;
            return false;
        }
        if (!locked || hypotf(x - anchorX, y - anchorY) > .075f) {
            active = true;
            locked = false;
        }
        return active;
    }
};

struct PadStep {
    int held = 0; // -1 left, +1 right, -2 up, +2 down
    int update(float x, float y, float hatX, float hatY) {
        if (fabsf(hatX) > .5f || fabsf(hatY) > .5f) {
            x = hatX;
            y = hatY;
        }
        bool vertical = fabsf(y) > fabsf(x);
        float v = vertical ? y : x;
        if (fabsf(v) < .32f) held = 0;
        if (fabsf(v) < .57f) return 0;
        int dir = (v < 0 ? -1 : 1) * (vertical ? 2 : 1);
        // A diagonal stick must return to neutral before the next step.
        if (held && held != -dir) return 0;
        return held = dir;
    }
};

#ifdef __ANDROID__
#include <android/input.h>
#include "common.h"

struct PadInput {
    SonyAim aim;
    // Activity.padProfile returns the virtual pad bit (16) and a bit
    // for each orientation axis. Buttons-only mode lacks the low four.
    static constexpr int fullSony = 31;
    struct Device {
        int id = -1, profile = 0;
        double check = 0, log = 0, last = 0;
        PadStep step;
    } devices[4];
    jmethodID profile = nullptr;
    double logKey = 0;

    void init(ovrJava &java, jclass cls) {
        profile = java.Env->GetMethodID(cls, "padProfile", "(I)I");
    }
    Device &lookup(ovrJava &java, int id, double now) {
        Device *slot = devices;
        for (auto &candidate : devices) {
            if (candidate.id == id) {
                slot = &candidate;
                break;
            }
            if (candidate.last < slot->last) slot = &candidate;
        }
        Device &d = *slot;
        if (d.id != id) {
            d = {};
            d.id = id;
        }
        d.last = now;
        if (now >= d.check) {
            int p = java.Env->CallIntMethod(java.ActivityObject, profile, id);
            if (java.Env->ExceptionCheck()) {
                java.Env->ExceptionClear();
                p = -1;
            }
            if (d.profile != p) d.log = 0;
            d.profile = p;
            d.check = now + (p < 0 ? .25 : 2);
        }
        return d;
    }
    void poll(ovrJava &java, double now) {
        if (aim.device >= 0 && lookup(java, aim.device, now).profile != fullSony)
            aim = {};
    }
    bool key(ovrJava &java, AInputEvent *event, int code) {
        double now = NowSeconds();
        int id = AInputEvent_getDeviceId(event);
        auto &d = lookup(java, id, now);
        // Record only controller controls. Ignore keyboard input.
        bool control = (code >= AKEYCODE_DPAD_UP && code <= AKEYCODE_DPAD_CENTER) ||
                       (code >= AKEYCODE_BUTTON_A && code <= AKEYCODE_BUTTON_MODE) ||
                       (code >= AKEYCODE_BUTTON_1 && code <= AKEYCODE_BUTTON_16);
        if (control && now >= logKey) {
            LOGI("Pad key id=%d source=%#x profile=%d code=%d", id, AInputEvent_getSource(event), d.profile, code);
            logKey = now + 1;
        }
        if (code == AKEYCODE_BUTTON_1 && d.profile == fullSony) {
            aim.recenter(id);
            return true;
        }
        return false;
    }

    int motion(ovrJava &java, AInputEvent *event) {
        int id = AInputEvent_getDeviceId(event);
        double now = NowSeconds();
        auto &d = lookup(java, id, now);
        auto axis = [&](int a) { return AMotionEvent_getAxisValue(event, a, 0); };
        float x = axis(AMOTION_EVENT_AXIS_X), y = axis(AMOTION_EVENT_AXIS_Y);
        float hx = axis(AMOTION_EVENT_AXIS_HAT_X), hy = axis(AMOTION_EVENT_AXIS_HAT_Y);
        float qx = axis(AMOTION_EVENT_AXIS_RX), qy = axis(AMOTION_EVENT_AXIS_RY);
        float qz = axis(AMOTION_EVENT_AXIS_RUDDER), qw = axis(AMOTION_EVENT_AXIS_WHEEL);
        int step = d.step.update(x, y, hx, hy);
        if (d.step.held) aim.navigate(now);
        if (d.profile == fullSony) aim.sample(id, qx, qy, qz, qw, now);
        if (now >= d.log) {
            LOGI("Pad motion id=%d source=%#x profile=%d stick=%.2f,%.2f hat=%.0f,%.0f q=%.3f,%.3f,%.3f,%.3f aim=%d %.3f,%.3f",
                 id, AInputEvent_getSource(event), d.profile, x, y, hx, hy, qx, qy, qz, qw, aim.active, aim.x, aim.y);
            d.log = now + 2;
        }
        return step;
    }
};
#endif
