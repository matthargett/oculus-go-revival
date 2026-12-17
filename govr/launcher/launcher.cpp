#include <algorithm>
#include <android_native_app_glue.h>
#include <android/keycodes.h>
#include "screen.h"
#include "VrApi_Input.h"
#include "renderer.h"

namespace {
enum class Control { Gaze, Keys, Sony, Remote, Mouse };

struct Ray {
    float yaw, slope;
    static Ray forward(const Mat &m) {
        float d = fmaxf(.001f, hypotf(m.M[0][2], m.M[2][2]));
        return {atan2f(-m.M[0][2], m.M[2][2]), -m.M[1][2] / d};
    }
    bool moved(Ray from, float threshold) const {
        return fabsf(from.yaw - yaw) > threshold || fabsf(from.slope - slope) > threshold;
    }
};

struct Launcher {
    android_app *app;
    Egl egl;
    ovrJava java{};
    ovrMobile *vr = nullptr;
    Renderer scene;
    Menu menu;
    jmethodID generation, catalog, launch, sony;
    int version = 0, stick = 0, lastDevice = -1;
    bool resumed = false, center = true, dwell = false, isSony = false;
    long long frame = 0;
    uint32_t previous = 0;
    Control source = Control::Gaze;
    Mat world{}, tilt{};
    Ray look{}, headAnchor{}, padAnchor{}, remoteAnchor{};
    double unlockAt = 0, lastLaunch = -10, failedUntil = 0;

    bool error() {
        if (!java.Env->ExceptionCheck())
            return false;
        java.Env->ExceptionDescribe();
        java.Env->ExceptionClear();
        return true;
    }
    bool init() {
        auto c = java.Env->GetObjectClass(java.ActivityObject);
        generation = java.Env->GetMethodID(c, "generation", "()I");
        catalog = java.Env->GetMethodID(c, "catalog", "()I");
        launch = java.Env->GetMethodID(c, "launch", "(I)Z");
        sony = java.Env->GetMethodID(c, "sony", "(I)Z");
        bool ok = !error() && scene.init(java, c);
        java.Env->DeleteLocalRef(c);
        return ok;
    }
    void refresh() {
        version = java.Env->CallIntMethod(java.ActivityObject, generation);
        int flags = java.Env->CallIntMethod(java.ActivityObject, catalog);
        if (error())
            flags = 0;
        menu.set(flags);
        dwell = flags & 16;
        center = true;
        stick = previous = 0;
        source = Control::Gaze;
        lastDevice = -1;
    }
    void open() {
        double now = NowSeconds();
        if (!menu.count || now - lastLaunch < 1 || now < failedUntil)
            return;
        lastLaunch = now;
        int id = menu.entries[menu.selected];
        LOGI("Launcher open %d", id);
        bool opened = java.Env->CallBooleanMethod(java.ActivityObject, launch, id);
        if (error() || !opened) {
            failedUntil = now + 3;
            refresh();
        }
    }
    void move(int step) {
        source = Control::Keys;
        headAnchor = look;
        unlockAt = NowSeconds() + .45;
        menu.navigate(step);
    }
    int key(int code) {
        switch (code) {
        case AKEYCODE_DPAD_LEFT:
        case AKEYCODE_DPAD_UP:
            move(-1);
            break;
        case AKEYCODE_DPAD_RIGHT:
        case AKEYCODE_DPAD_DOWN:
            move(1);
            break;
        case AKEYCODE_SPACE:
        case AKEYCODE_ENTER:
        case AKEYCODE_DPAD_CENTER:
        case AKEYCODE_BUTTON_A:
        case AKEYCODE_BUTTON_R2:
            open();
            break;
        case AKEYCODE_BUTTON_MODE:
        case AKEYCODE_BUTTON_START:
            refresh();
            break;
        case AKEYCODE_BACK:
        case AKEYCODE_BUTTON_B:
            ANativeActivity_finish(app->activity);
            break;
        default:
            return 0;
        }
        return 1;
    }

    void point(Control device, Ray ray) {
        source = device;
        menu.point(ray.yaw, ray.slope, NowSeconds());
        headAnchor = look;
        unlockAt = NowSeconds() + .65;
    }

    void joystick(AInputEvent *event) {
        auto axis = [&](int a) { return AMotionEvent_getAxisValue(event, a, 0); };
        int id = AInputEvent_getDeviceId(event);
        if (lastDevice != id) {
            isSony = java.Env->CallBooleanMethod(java.ActivityObject, sony, id);
            if (error())
                isSony = false;
            lastDevice = id;
        }
        if (isSony) {
            ovrQuatf q{axis(AMOTION_EVENT_AXIS_RX), axis(AMOTION_EVENT_AXIS_RY),
                       axis(AMOTION_EVENT_AXIS_RUDDER), axis(AMOTION_EVENT_AXIS_WHEEL)};
            float len = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            if (len > .5f && len < 1.5f) {
                q.x /= len;
                q.y /= len;
                q.z /= len;
                q.w /= len;
                Ray pad = Ray::forward(ovrMatrix4f_CreateFromQuaternion(&q));
                if (source == Control::Sony || pad.moved(padAnchor, .035f)) {
                    padAnchor = pad;
                    if (source == Control::Sony || NowSeconds() >= unlockAt)
                        point(Control::Sony, pad);
                }
            }
        }
        float x = axis(AMOTION_EVENT_AXIS_HAT_X), y = axis(AMOTION_EVENT_AXIS_HAT_Y);
        if (x == 0 && y == 0) {
            x = axis(AMOTION_EVENT_AXIS_X);
            y = axis(AMOTION_EVENT_AXIS_Y);
        }
        float value = fabsf(x) >= fabsf(y) ? x : y;
        if (fabsf(value) < .35f)
            stick = 0;
        int step = value < -.64f ? -1 : value > .64f ? 1 : 0;
        if (step && step != stick) {
            move(step);
            stick = step;
        }
    }

    int input(AInputEvent *event) {
        if (!resumed || !app->window)
            return 0;
        if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY) {
            int code = AKeyEvent_getKeyCode(event);
            int action = AKeyEvent_getAction(event);
            if (code == AKEYCODE_VOLUME_UP || code == AKEYCODE_VOLUME_DOWN) {
                if (action == AKEY_EVENT_ACTION_UP &&
                    !(AKeyEvent_getFlags(event) & AKEY_EVENT_FLAG_CANCELED)) {
                    auto held = AKeyEvent_getEventTime(event) - AKeyEvent_getDownTime(event);
                    if (code == AKEYCODE_VOLUME_UP)
                        open();
                    else if (held > 500000000)
                        refresh();
                    else
                        move(1);
                }
                return 1;
            }
            if (action == AKEY_EVENT_ACTION_DOWN && !AKeyEvent_getRepeatCount(event))
                return key(code);
            return 1;
        }
        if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION)
            return 0;
        int src = AInputEvent_getSource(event);
        if ((src & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
            joystick(event);
            return 1;
        }
        if (src & AINPUT_SOURCE_CLASS_POINTER) {
            float u = AMotionEvent_getX(event, 0) / ANativeWindow_getWidth(app->window);
            float v = AMotionEvent_getY(event, 0) / ANativeWindow_getHeight(app->window);
            point(Control::Mouse, {(u - .5f) * 1.55f, (.5f - v) * .85f});
            if ((AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK) == AMOTION_EVENT_ACTION_DOWN &&
                menu.hover >= 0)
                open();
            return 1;
        }
        return 0;
    }

    void remote(const Mat &inverse) {
        uint32_t down = 0;
        ovrInputCapabilityHeader cap{};
        for (int i = 0; vrapi_EnumerateInputDevices(vr, i, &cap) >= 0; ++i) {
            if (cap.Type != ovrControllerType_TrackedRemote)
                continue;
            ovrInputStateTrackedRemote state{};
            state.Header.ControllerType = cap.Type;
            if (vrapi_GetCurrentInputState(vr, cap.DeviceID, &state.Header) < 0)
                continue;
            down |= state.Buttons;
            ovrTracking pose{};
            if (vrapi_GetInputTrackingState(vr, cap.DeviceID, 0, &pose) < 0 ||
                !(pose.Status & VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED))
                continue;
            Ray hand =
                Ray::forward(inverse * ovrMatrix4f_CreateFromQuaternion(&pose.HeadPose.Pose.Orientation));
            if (source == Control::Remote || hand.moved(remoteAnchor, .035f)) {
                remoteAnchor = hand;
                if (source == Control::Remote || NowSeconds() >= unlockAt)
                    point(Control::Remote, hand);
            }
        }
        uint32_t pressed = down & ~previous;
        previous = down;
        if (pressed & ovrButton_Back)
            key(AKEYCODE_BACK);
        else if (pressed & (ovrButton_A | ovrButton_Trigger | ovrButton_Enter))
            open();
    }

    void leave() {
        if (vr)
            vrapi_LeaveVrMode(vr);
        vr = nullptr;
    }
    void enter() {
        if (vr || !resumed || !app->window || app->destroyRequested)
            return;
        auto p = vrapi_DefaultModeParms(&java);
        p.Flags &= ~VRAPI_MODE_FLAG_RESET_WINDOW_FULLSCREEN;
        p.Flags |= VRAPI_MODE_FLAG_NATIVE_WINDOW;
        p.Display = (size_t)egl.display;
        p.WindowSurface = (size_t)app->window;
        p.ShareContext = (size_t)egl.context;
        vr = vrapi_EnterVrMode(&p);
        if (!vr) {
            LOGE("Launcher could not enter VR");
            resumed = false;
            ANativeActivity_finish(app->activity);
        } else
            refresh();
    }
    void draw() {
        if (frame % 15 == 0 && java.Env->CallIntMethod(java.ActivityObject, generation) != version)
            refresh();
        double time = vrapi_GetPredictedDisplayTime(vr, ++frame);
        auto pose = vrapi_GetPredictedTracking2(vr, time);
        auto head = ovrMatrix4f_CreateFromQuaternion(&pose.HeadPose.Pose.Orientation);
        const bool firstPose = center;
        if (center) {
            Ray aim = Ray::forward(head);
            auto p = pose.HeadPose.Pose.Position;
            world = ovrMatrix4f_CreateTranslation(p.x, p.y, p.z) * rotation(0, -aim.yaw);
            tilt = rotation(std::clamp(atanf(aim.slope), -.36f, .36f), 0);
            center = false;
        }
        auto model = world * tilt;
        auto inverse = ovrMatrix4f_Transpose(&model);
        look = Ray::forward(inverse * head);
        double now = NowSeconds();
        // A resting gaze on the seam between cards must not randomize the
        // initial gamepad selection. Preserve the last card on a PS return.
        if (firstPose && !dwell) {
            source = Control::Keys;
            headAnchor = look;
            unlockAt = now + .25;
        }
        if (source != Control::Gaze && now > unlockAt && look.moved(headAnchor, .11f))
            source = Control::Gaze;
        if (source == Control::Gaze)
            menu.point(look.yaw, look.slope, now);
        remote(inverse);

        float progress = 0;
        if (dwell && source == Control::Gaze && menu.hover >= 0) {
            progress = (now - menu.since) / 1.65;
            if (progress >= 1) {
                move(0);
                open();
            }
        }
        int hint = now < failedUntil ? 12 : !menu.count ? 10 : dwell ? 11 : 9;
        auto layer = vrapi_DefaultLayerProjection2();
        scene.render(layer, pose, frame % 3, world, tilt, menu, hint, progress);
        const ovrLayerHeader2 *layers[] = {&layer.Header};
        ovrSubmitFrameDescription2 desc{};
        desc.SwapInterval = 1;
        desc.FrameIndex = frame;
        desc.DisplayTime = time;
        desc.LayerCount = 1;
        desc.Layers = layers;
        vrapi_SubmitFrame2(vr, &desc);
    }
};
} // namespace

void android_main(android_app *app) {
    Launcher c{};
    c.app = app;
    c.java.Vm = app->activity->vm;
    c.java.Vm->AttachCurrentThread(&c.java.Env, nullptr);
    c.java.ActivityObject = app->activity->clazz;
    auto init = vrapi_DefaultInitParms(&c.java);
    bool initialized = vrapi_Initialize(&init) == VRAPI_INITIALIZE_SUCCESS;
    // Leave Android gamepad keys and motion on the NativeActivity queue.
    if (initialized) vrapi_SetPropertyInt(&c.java, VRAPI_EAT_NATIVE_GAMEPAD_EVENTS, 0);
    bool context = initialized && c.egl.Create();
    if (!context || !c.init()) {
        LOGE("Launcher initialization failed");
        ANativeActivity_finish(app->activity);
    } else {
        app->userData = &c;
        app->onInputEvent = [](android_app *a, AInputEvent *event) {
            return static_cast<Launcher *>(a->userData)->input(event);
        };
        app->onAppCmd = [](android_app *a, int32_t cmd) {
            auto &c = *static_cast<Launcher *>(a->userData);
            if (cmd == APP_CMD_RESUME)
                c.resumed = true;
            if (cmd == APP_CMD_PAUSE)
                c.resumed = false;
            if (cmd == APP_CMD_TERM_WINDOW || cmd == APP_CMD_PAUSE || cmd == APP_CMD_DESTROY)
                c.leave();
        };
    }
    while (!app->destroyRequested) {
        android_poll_source *source = nullptr;
        if (ALooper_pollOnce(c.vr ? 0 : -1, nullptr, nullptr, (void **)&source) >= 0 && source) {
            source->process(app, source);
            if (app->userData)
                c.enter();
        }
        if (c.vr)
            c.draw();
    }
    c.leave();
    if (context)
        c.scene.destroy();
    c.egl.Destroy();
    if (initialized)
        vrapi_Shutdown();
    c.java.Vm->DetachCurrentThread();
}
