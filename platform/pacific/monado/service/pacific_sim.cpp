// SPDX-License-Identifier: MIT
// Scripted head position, Touch or PS VR2 Sense controllers, articulated
// hands and a gamepad for profile training. Built only with PACIFIC_SIM=1.
// Present only when the mode file /data/local/tmp/apptest/sim-mode or the
// property debug.pacific.sim holds 0-1023 at service start. Add 1 for 6DoF,
// 2 for controllers, 4 for hands, 8 for the right controller alone, 16 to
// make the controllers PS VR2 Sense, 128 for a gamepad in the gamepad role.
// See SIM.md.
#include "pacific_sim_mode.h"
#include "xrt/xrt_device.h"
#include "xrt/xrt_system.h"
#include "util/u_device.h"
#include "util/u_hand_simulation.h"
#include "util/u_tracking_origin.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <time.h>
#ifdef __ANDROID__
#include <android/log.h>
#define NOTE(...) __android_log_print(ANDROID_LOG_INFO, "PacificSim", __VA_ARGS__)
#define WARN(...) __android_log_print(ANDROID_LOG_WARN, "PacificSim", __VA_ARGS__)
#else
#define NOTE(...) (fprintf(stderr, "PacificSim " __VA_ARGS__), fputc('\n', stderr))
#define WARN(...) NOTE(__VA_ARGS__)
#endif

namespace {
using namespace pacific_sim_mode;
// KIND is what the held controllers are: 0 a Touch, SENSE a PS VR2 Sense. Its other values are kept for
// further kinds and give a Touch until then.
enum { SIX = 1, CONTROLLERS = 2, HANDS = 4, ONE = 8, KIND = 16 | 32 | 64, SENSE = 16, PAD = 128 };
enum What { TOUCH, HAND, SENSE_HELD, GAMEPAD };
enum { PARTS = 7, OUTPUTS = 4 };
// Left and right Touch, left and right hand, left and right Sense, the gamepad. The first four are the
// devices and the order of the build before the Sense and the gamepad were added.
constexpr What whats[PARTS] = {TOUCH, TOUCH, HAND, HAND, SENSE_HELD, SENSE_HELD, GAMEPAD};
constexpr double TAU = 6.283185307179586;

struct Part {
    xrt_device base;
    int hand;
    bool controller;
    What what;
    int index;
};

struct Sim {
    xrt_tracking_origin origin;
    Part *part[PARTS];
    int32_t index[PARTS];
    decltype(xrt_device::get_tracked_pose) originalPose;
    decltype(xrt_device::get_view_poses) originalViews;
    decltype(xrt_system_devices::get_roles) originalRoles;
    std::atomic<int64_t> polled{0};
    std::atomic<int> current{0};
    const char *file = deviceFile;
    int source = FROM_FILE;  // The source that gave the mode at start. The only one read after that.
    std::atomic<float> yaw{0};
    std::mutex mutex;
    int assigned = -1;
    uint64_t generation = 0;
    std::atomic<int64_t> said[PARTS][OUTPUTS];  // When an output last wrote its line.
    std::atomic<unsigned> sent[PARTS][OUTPUTS];
} sim;

int64_t monotonic() {
    timespec ts{};
    return clock_gettime(CLOCK_MONOTONIC, &ts) ? 0 : int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

// One read per 50 ms on whichever caller arrives first, the compositor's
// head-pose call included, and only of the source that gave the mode at
// start. No thread, and no lock on that path. When that source is not valid
// the last value stays. The other source is not read after the start.
int mode() {
    const int64_t now = monotonic();
    int64_t last = sim.polled.load();
    if (now - last > 50000000 && sim.polled.compare_exchange_strong(last, now)) {
        const int next = pacific_sim_mode::next(sim.file, sim.source, sim.current.load());
        if (sim.current.exchange(next) != next) NOTE("mode=%d source=%s", next, sourceName[sim.source]);
    }
    return sim.current.load();
}

// The paths are functions of the requested time only, so every caller sees
// one path. A controller or hand also turns with the yaw of the newest head
// call by any thread, which is not a function of the requested time.
float wave(int64_t t, double hz, double phase = 0) {
    return float(std::sin(TAU * std::fmod(t * 1e-9 * hz + phase, 1.0)));
}
float pulse(int64_t t, double seconds, double phase) {
    const double p = std::fmod(t * 1e-9 / seconds + phase, 1.0);
    return p < .15 ? float(std::sin(TAU / 2 * p / .15)) : 0;
}
// The finger of a pulse, for a control with a proximity sensor: it arrives over the twentieth of the
// period before the pulse, rests on the control during it and leaves over the twentieth after it.
float near(int64_t t, double seconds, double phase) {
    const double p = std::fmod(t * 1e-9 / seconds + phase + .05, 1.0);
    return float(p < .05 ? p / .05 : p < .20 ? 1 : p < .25 ? (.25 - p) / .05 : 0);
}
// A face button of a Sense: 2 while pressed, 15 % of the period, 1 while only touched, to 30 % in all.
int face(int64_t t, double phase) {
    const double p = std::fmod(t * 1e-9 / 10 + phase, 1.0);
    return p >= .075 && p < .225 ? 2 : p < .30;
}
// The wrist roll of a Sense about its own z axis, and its rate, from one function of the time.
constexpr double rollHz = .2, rollRadians = .5;
double rollTurn(const Part &p, int64_t t) { return std::fmod(t * 1e-9 * rollHz + .5 * p.hand, 1.0); }

xrt_vec3 eye(int m, int64_t t) {
    xrt_vec3 p{0, 1.6f, 0};
    if (m & SIX) {
        p.x += .15f * wave(t, .10);
        p.y += .05f * wave(t, .17);
        p.z += .15f * wave(t, .13);
    }
    return p;
}

void place(xrt_space_relation *out, int64_t t) {
    unsigned flags = out->relation_flags;
    if (!(flags & XRT_SPACE_RELATION_ORIENTATION_VALID_BIT)) return;
    const int m = mode();
    const xrt_quat &q = out->pose.orientation;
    sim.yaw.store(std::atan2(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y)));
    out->pose.position = eye(m, t);
    flags |= XRT_SPACE_RELATION_POSITION_VALID_BIT;
    if (m & SIX) flags |= XRT_SPACE_RELATION_POSITION_TRACKED_BIT;
    out->relation_flags = xrt_space_relation_flags(flags);
}

// In front of the viewer, following head yaw and position.
xrt_result_t pose(xrt_device *d, xrt_input_name, int64_t t, xrt_space_relation *out) {
    const Part &p = *reinterpret_cast<Part *>(d);
    const int m = mode();
    const float yaw = sim.yaw.load(), s = std::sin(yaw), c = std::cos(yaw);
    const xrt_vec3 h = eye(m, t);
    const float x = (p.hand ? .2f : -.2f) + .05f * wave(t, .31, .5 * p.hand);
    const float y = -.3f + .05f * wave(t, .23, .25 * p.hand), z = -.45f + .05f * wave(t, .19);
    *out = XRT_SPACE_RELATION_ZERO;
    out->pose.position = {h.x + c * x + s * z, h.y + y, h.z - s * x + c * z};
    out->pose.orientation = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    unsigned flags = XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_POSITION_VALID_BIT |
                     XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
    if (p.what == SENSE_HELD) {
        // As a controller with a gyroscope reports it: the roll and the rate that belongs to it, for the
        // time asked. The rate is about the roll axis as the tracking origin sees it. The turn that
        // follows the head's yaw is not in it: that yaw is the newest head call's, not a path in time.
        const double turn = TAU * rollTurn(p, t);
        const float roll = float(rollRadians * std::sin(turn));
        const float rate = float(rollRadians * TAU * rollHz * std::cos(turn));
        const float sr = std::sin(roll / 2), cr = std::cos(roll / 2), sy = std::sin(yaw / 2), cy = std::cos(yaw / 2);
        out->pose.orientation = {sy * sr, sy * cr, cy * sr, cy * cr};
        out->angular_velocity = {s * rate, 0, c * rate};
        flags |= XRT_SPACE_RELATION_ANGULAR_VELOCITY_VALID_BIT;
    }
    // A 3DoF controller keeps an estimated position. A hand is always located.
    if (!p.controller || (m & SIX)) flags |= XRT_SPACE_RELATION_POSITION_TRACKED_BIT;
    out->relation_flags = xrt_space_relation_flags(flags);
    return XRT_SUCCESS;
}

// The gamepad's own orientation, as its gyroscope would give it: a roll about z of +-0.5 rad in 5 s with
// its rate, and no position at all. Only XR_MNDX_xdev_space asks for it. The Xbox profile has no pose.
xrt_result_t padPose(xrt_device *, xrt_input_name name, int64_t t, xrt_space_relation *out) {
    *out = XRT_SPACE_RELATION_ZERO;
    if (name != XRT_INPUT_GENERIC_TRACKER_POSE) return XRT_ERROR_INPUT_UNSUPPORTED;
    const double turn = TAU * std::fmod(t * 1e-9 * rollHz, 1.0);
    const float roll = float(rollRadians * std::sin(turn));
    out->pose.orientation = {0, 0, std::sin(roll / 2), std::cos(roll / 2)};
    out->angular_velocity = {0, 0, float(rollRadians * TAU * rollHz * std::cos(turn))};
    out->relation_flags = xrt_space_relation_flags(XRT_SPACE_RELATION_ORIENTATION_VALID_BIT |
                                                   XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT |
                                                   XRT_SPACE_RELATION_ANGULAR_VELOCITY_VALID_BIT);
    return XRT_SUCCESS;
}

// Nothing vibrates. The call succeeds, as a client's haptic call must, and is counted and named in the
// log so that a check can see it arrive: one line per output and second, since a client may send one
// per frame.
xrt_result_t output(xrt_device *d, xrt_output_name name, const xrt_output_value *value) {
    const Part &p = *reinterpret_cast<Part *>(d);
    for (size_t i = 0; i < d->output_count && i < OUTPUTS; ++i) {
        if (d->outputs[i].name != name) continue;
        const unsigned n = ++sim.sent[p.index][i];
        const int64_t now = monotonic();
        int64_t last = sim.said[p.index][i].load();
        if ((!last || now - last > 1000000000) && sim.said[p.index][i].compare_exchange_strong(last, now)) {
            NOTE("output device=\"%s\" name=0x%x type=%d amplitude=%.2f calls=%u", d->str, unsigned(name),
                 int(value->type),
                 value->type == XRT_OUTPUT_VALUE_TYPE_VIBRATION ? value->vibration.amplitude : -1.f, n);
        }
        return XRT_SUCCESS;
    }
    return XRT_ERROR_OUTPUT_UNSUPPORTED;
}

float select(const Part &p, int64_t t) { return pulse(t, 4, .5 * p.hand); }
float squeeze(const Part &p, int64_t t) { return pulse(t, 6, .25 + .5 * p.hand); }

xrt_result_t update(xrt_device *d) {
    const Part &p = *reinterpret_cast<Part *>(d);
    const int64_t t = monotonic();
    const float trigger = select(p, t), grip = squeeze(p, t);
    // A Sense: the trigger and the squeeze as a Touch's, with the finger's approach before each. The
    // thumbstick goes round at full deflection once in 2 s. Both face buttons are pressed, half a
    // period apart. The PS, share and options buttons are never pressed: Monado gives a Touch
    // binding's left menu the left PS button, and Chromium ends the session on menu.
    const float reach = near(t, 4, .5 * p.hand), close = near(t, 6, .25 + .5 * p.hand);
    const int lower = face(t, .6 + .5 * p.hand), upper = face(t, .1 + .5 * p.hand);
    // The gamepad: each control has a time of its own in a round of 8 s, so that no two buttons of a
    // group are down together. Menu and view are never pressed.
    const int64_t second = t / 1000000000 % 8;
    const auto turn = [&](int quarter) { return second / 2 == quarter && second % 2 == 0; };
    for (size_t i = 0; i < d->input_count; ++i) {
        xrt_input &in = d->inputs[i];
        in.timestamp = t;
        in.value = {};
        switch (in.name) {
        case XRT_INPUT_TOUCH_TRIGGER_VALUE:
        case XRT_INPUT_PSSENSE_TRIGGER_VALUE:
        case XRT_INPUT_HAND_PINCH_VALUE:
        case XRT_INPUT_HAND_AIM_ACTIVATE_VALUE: in.value.vec1.x = trigger; break;
        case XRT_INPUT_TOUCH_SQUEEZE_VALUE:
        case XRT_INPUT_HAND_GRASP_VALUE: in.value.vec1.x = grip; break;
        case XRT_INPUT_TOUCH_TRIGGER_TOUCH:
        case XRT_INPUT_PSSENSE_TRIGGER_TOUCH: in.value.boolean = trigger > 0; break;
        case XRT_INPUT_PSSENSE_TRIGGER_CLICK: in.value.boolean = trigger > .9f; break;
        case XRT_INPUT_PSSENSE_TRIGGER_PROXIMITY_FLOAT: in.value.vec1.x = reach; break;
        // The real driver's threshold (pssense_driver.c:1405, 1410 at the pin).
        case XRT_INPUT_PSSENSE_TRIGGER_PROXIMITY: in.value.boolean = reach > .7f; break;
        case XRT_INPUT_PSSENSE_SQUEEZE_CLICK: in.value.boolean = grip > .5f; break;
        case XRT_INPUT_PSSENSE_SQUEEZE_TOUCH: in.value.boolean = grip > 0; break;
        case XRT_INPUT_PSSENSE_SQUEEZE_PROXIMITY_FLOAT: in.value.vec1.x = close; break;
        case XRT_INPUT_PSSENSE_SQUEEZE_PROXIMITY: in.value.boolean = close > .7f; break;
        case XRT_INPUT_PSSENSE_THUMBSTICK:
            in.value.vec2 = {wave(t, .5, .5 * p.hand), wave(t, .5, .25 + .5 * p.hand)};
            break;
        case XRT_INPUT_PSSENSE_SQUARE_CLICK:
        case XRT_INPUT_PSSENSE_CROSS_CLICK: in.value.boolean = lower == 2; break;
        case XRT_INPUT_PSSENSE_SQUARE_TOUCH:
        case XRT_INPUT_PSSENSE_CROSS_TOUCH: in.value.boolean = lower > 0; break;
        case XRT_INPUT_PSSENSE_TRIANGLE_CLICK:
        case XRT_INPUT_PSSENSE_CIRCLE_CLICK: in.value.boolean = upper == 2; break;
        case XRT_INPUT_PSSENSE_TRIANGLE_TOUCH:
        case XRT_INPUT_PSSENSE_CIRCLE_TOUCH: in.value.boolean = upper > 0; break;
        case XRT_INPUT_XBOX_THUMBSTICK_LEFT: in.value.vec2 = {wave(t, .5), wave(t, .5, .25)}; break;
        case XRT_INPUT_XBOX_THUMBSTICK_RIGHT: in.value.vec2 = {wave(t, .25, .5), wave(t, .25, .75)}; break;
        case XRT_INPUT_XBOX_LEFT_TRIGGER_VALUE: in.value.vec1.x = pulse(t, 6, .25); break;
        case XRT_INPUT_XBOX_RIGHT_TRIGGER_VALUE: in.value.vec1.x = pulse(t, 4, 0); break;
        case XRT_INPUT_XBOX_A_CLICK:
        case XRT_INPUT_XBOX_DPAD_UP_CLICK:
        case XRT_INPUT_XBOX_SHOULDER_LEFT_CLICK:
        case XRT_INPUT_XBOX_THUMBSTICK_LEFT_CLICK: in.value.boolean = turn(0); break;
        case XRT_INPUT_XBOX_B_CLICK:
        case XRT_INPUT_XBOX_DPAD_RIGHT_CLICK:
        case XRT_INPUT_XBOX_SHOULDER_RIGHT_CLICK:
        case XRT_INPUT_XBOX_THUMBSTICK_RIGHT_CLICK: in.value.boolean = turn(1); break;
        case XRT_INPUT_XBOX_X_CLICK:
        case XRT_INPUT_XBOX_DPAD_DOWN_CLICK: in.value.boolean = turn(2); break;
        case XRT_INPUT_XBOX_Y_CLICK:
        case XRT_INPUT_XBOX_DPAD_LEFT_CLICK: in.value.boolean = turn(3); break;
        case XRT_INPUT_TOUCH_THUMBSTICK: in.value.vec2 = {.3f * wave(t, .5), .3f * wave(t, .5, .25)}; break;
        case XRT_INPUT_TOUCH_X_CLICK:
        case XRT_INPUT_TOUCH_A_CLICK: in.value.boolean = pulse(t, 10, .6 + .5 * p.hand) > .5f; break;
        case XRT_INPUT_TOUCH_X_TOUCH:
        case XRT_INPUT_TOUCH_A_TOUCH: in.value.boolean = pulse(t, 10, .6 + .5 * p.hand) > 0; break;
        case XRT_INPUT_TOUCH_THUMBSTICK_TOUCH:
        case XRT_INPUT_PSSENSE_THUMBSTICK_TOUCH:
        case XRT_INPUT_HAND_PINCH_READY:
        case XRT_INPUT_HAND_AIM_ACTIVATE_READY:
        case XRT_INPUT_HAND_GRASP_READY: in.value.boolean = true; break;
        default: break;
        }
    }
    return XRT_SUCCESS;
}

xrt_result_t joints(xrt_device *d, xrt_input_name, int64_t t, xrt_hand_joint_set *out, int64_t *when) {
    const Part &p = *reinterpret_cast<Part *>(d);
    xrt_space_relation root;
    pose(d, XRT_INPUT_HAND_GRIP_POSE, t, &root);
    root.relation_flags = xrt_space_relation_flags(root.relation_flags | XRT_SPACE_RELATION_POSITION_TRACKED_BIT);
    const float pinch = select(p, t), fist = squeeze(p, t);
    const u_hand_tracking_curl_values curl{fist, fist, fist, pinch, pinch};
    u_hand_sim_simulate_for_valve_index_knuckles(&curl, p.hand ? XRT_HAND_RIGHT : XRT_HAND_LEFT, &root, out);
    out->is_active = (mode() & HANDS) != 0;
    *when = t;
    return XRT_SUCCESS;
}

Part *create(int index) {
    const What what = whats[index];
    const int hand = index & 1;
    const bool controller = what != HAND;
    static const xrt_input_name touch[2][5] = {
        {XRT_INPUT_TOUCH_X_CLICK, XRT_INPUT_TOUCH_X_TOUCH, XRT_INPUT_TOUCH_Y_CLICK, XRT_INPUT_TOUCH_Y_TOUCH,
         XRT_INPUT_TOUCH_MENU_CLICK},
        {XRT_INPUT_TOUCH_A_CLICK, XRT_INPUT_TOUCH_A_TOUCH, XRT_INPUT_TOUCH_B_CLICK, XRT_INPUT_TOUCH_B_TOUCH,
         XRT_INPUT_TOUCH_SYSTEM_CLICK}};
    static const xrt_input_name common[] = {
        XRT_INPUT_TOUCH_SQUEEZE_VALUE,    XRT_INPUT_TOUCH_TRIGGER_TOUCH,    XRT_INPUT_TOUCH_TRIGGER_VALUE,
        XRT_INPUT_TOUCH_THUMBSTICK_CLICK, XRT_INPUT_TOUCH_THUMBSTICK_TOUCH, XRT_INPUT_TOUCH_THUMBSTICK,
        XRT_INPUT_TOUCH_THUMBREST_TOUCH,  XRT_INPUT_TOUCH_GRIP_POSE,        XRT_INPUT_TOUCH_AIM_POSE};
    static const xrt_input_name bare[] = {
        XRT_INPUT_HAND_GRIP_POSE,   XRT_INPUT_HAND_AIM_POSE,           XRT_INPUT_HAND_PINCH_POSE,
        XRT_INPUT_HAND_POKE_POSE,   XRT_INPUT_HAND_PINCH_VALUE,        XRT_INPUT_HAND_PINCH_READY,
        XRT_INPUT_HAND_GRASP_VALUE, XRT_INPUT_HAND_GRASP_READY,        XRT_INPUT_HAND_AIM_ACTIVATE_VALUE,
        XRT_INPUT_HAND_AIM_ACTIVATE_READY};
    // The 25 inputs and 2 outputs of the real driver (pssense_driver.c:70-94, 1817-1818 at the pin), and
    // the 18 inputs and 4 outputs of the Xbox profile (xrt_defines.h:1153-1170, 1726-1729) with one pose
    // input for the gamepad's orientation.
    static const xrt_input_name sense[] = {
        XRT_INPUT_PSSENSE_PS_CLICK,          XRT_INPUT_PSSENSE_SHARE_CLICK,
        XRT_INPUT_PSSENSE_OPTIONS_CLICK,     XRT_INPUT_PSSENSE_SQUARE_CLICK,
        XRT_INPUT_PSSENSE_SQUARE_TOUCH,      XRT_INPUT_PSSENSE_TRIANGLE_CLICK,
        XRT_INPUT_PSSENSE_TRIANGLE_TOUCH,    XRT_INPUT_PSSENSE_CROSS_CLICK,
        XRT_INPUT_PSSENSE_CROSS_TOUCH,       XRT_INPUT_PSSENSE_CIRCLE_CLICK,
        XRT_INPUT_PSSENSE_CIRCLE_TOUCH,      XRT_INPUT_PSSENSE_SQUEEZE_CLICK,
        XRT_INPUT_PSSENSE_SQUEEZE_TOUCH,     XRT_INPUT_PSSENSE_SQUEEZE_PROXIMITY,
        XRT_INPUT_PSSENSE_SQUEEZE_PROXIMITY_FLOAT, XRT_INPUT_PSSENSE_TRIGGER_CLICK,
        XRT_INPUT_PSSENSE_TRIGGER_TOUCH,     XRT_INPUT_PSSENSE_TRIGGER_VALUE,
        XRT_INPUT_PSSENSE_TRIGGER_PROXIMITY, XRT_INPUT_PSSENSE_TRIGGER_PROXIMITY_FLOAT,
        XRT_INPUT_PSSENSE_THUMBSTICK,        XRT_INPUT_PSSENSE_THUMBSTICK_CLICK,
        XRT_INPUT_PSSENSE_THUMBSTICK_TOUCH,  XRT_INPUT_PSSENSE_GRIP_POSE,
        XRT_INPUT_PSSENSE_AIM_POSE};
    static const xrt_input_name pad[] = {
        XRT_INPUT_XBOX_MENU_CLICK,            XRT_INPUT_XBOX_VIEW_CLICK,          XRT_INPUT_XBOX_A_CLICK,
        XRT_INPUT_XBOX_B_CLICK,               XRT_INPUT_XBOX_X_CLICK,             XRT_INPUT_XBOX_Y_CLICK,
        XRT_INPUT_XBOX_DPAD_DOWN_CLICK,       XRT_INPUT_XBOX_DPAD_RIGHT_CLICK,    XRT_INPUT_XBOX_DPAD_UP_CLICK,
        XRT_INPUT_XBOX_DPAD_LEFT_CLICK,       XRT_INPUT_XBOX_SHOULDER_LEFT_CLICK, XRT_INPUT_XBOX_SHOULDER_RIGHT_CLICK,
        XRT_INPUT_XBOX_THUMBSTICK_LEFT_CLICK, XRT_INPUT_XBOX_THUMBSTICK_LEFT,     XRT_INPUT_XBOX_THUMBSTICK_RIGHT_CLICK,
        XRT_INPUT_XBOX_THUMBSTICK_RIGHT,      XRT_INPUT_XBOX_LEFT_TRIGGER_VALUE,  XRT_INPUT_XBOX_RIGHT_TRIGGER_VALUE,
        XRT_INPUT_GENERIC_TRACKER_POSE};
    static const xrt_output_name padOut[OUTPUTS] = {XRT_OUTPUT_NAME_XBOX_HAPTIC_LEFT, XRT_OUTPUT_NAME_XBOX_HAPTIC_RIGHT,
                                                    XRT_OUTPUT_NAME_XBOX_HAPTIC_LEFT_TRIGGER,
                                                    XRT_OUTPUT_NAME_XBOX_HAPTIC_RIGHT_TRIGGER};
    static const size_t inputs[] = {14, 11, std::size(sense), std::size(pad)}, outputs[] = {0, 0, 2, OUTPUTS};
    Part *p = U_DEVICE_ALLOCATE(Part, u_device_alloc_flags(0), inputs[what], outputs[what]);
    xrt_device &d = p->base;
    p->hand = hand;
    p->controller = controller;
    p->what = what;
    p->index = index;
    u_device_populate_function_pointers(&d, what == GAMEPAD ? padPose : pose, u_device_free);
    d.update_inputs = update;
    d.tracking_origin = &sim.origin;
    d.supported.orientation_tracking = d.supported.position_tracking = true;
    size_t n = 0;
    if (what == GAMEPAD) {
        d.name = XRT_DEVICE_XBOX_CONTROLLER;
        d.device_type = XRT_DEVICE_TYPE_GAMEPAD;
        d.supported.position_tracking = false;
        d.set_output = output;
        for (xrt_input_name name : pad) d.inputs[n++].name = name;
        for (size_t i = 0; i < OUTPUTS; ++i) d.outputs[i].name = padOut[i];
    } else if (what == SENSE_HELD) {
        d.name = XRT_DEVICE_PSSENSE;
        d.device_type = hand ? XRT_DEVICE_TYPE_RIGHT_HAND_CONTROLLER : XRT_DEVICE_TYPE_LEFT_HAND_CONTROLLER;
        d.set_output = output;
        for (xrt_input_name name : sense) d.inputs[n++].name = name;
        d.outputs[0].name = XRT_OUTPUT_NAME_PSSENSE_VIBRATION;
        d.outputs[1].name = XRT_OUTPUT_NAME_PSSENSE_TRIGGER_FEEDBACK;
    } else if (controller) {
        d.name = XRT_DEVICE_TOUCH_CONTROLLER;
        d.device_type = hand ? XRT_DEVICE_TYPE_RIGHT_HAND_CONTROLLER : XRT_DEVICE_TYPE_LEFT_HAND_CONTROLLER;
        for (xrt_input_name name : touch[hand]) d.inputs[n++].name = name;
        for (xrt_input_name name : common) d.inputs[n++].name = name;
    } else {
        // Only an unobstructed source. A held controller keeps these joints.
        d.name = XRT_DEVICE_EXT_HAND_INTERACTION;
        d.device_type = XRT_DEVICE_TYPE_HAND_TRACKER;
        d.supported.hand_tracking = true;
        d.get_hand_tracking = joints;
        d.begin_feature = d.end_feature = [](xrt_device *, xrt_device_feature_type) { return XRT_SUCCESS; };
        for (xrt_input_name name : bare) d.inputs[n++].name = name;
        d.inputs[n++].name = hand ? XRT_INPUT_HT_UNOBSTRUCTED_RIGHT : XRT_INPUT_HT_UNOBSTRUCTED_LEFT;
    }
    static const char *const kind[] = {"Touch", "hand", "PS VR2 Sense", "gamepad"};
    snprintf(d.str, sizeof(d.str), "Scripted %s %s", what == GAMEPAD ? "Xbox" : hand ? "right" : "left", kind[what]);
    snprintf(d.serial, sizeof(d.serial), "Pacific-sim-%d", index);
    return p;
}

// A controller owns its hand's role. A bare hand takes a role no controller
// holds. With ONE only the right controller is there, as on a headset with a
// single controller. The gamepad role is the gamepad's with PAD and nobody's
// without it: the builder would give it to the gamepad for good, since that
// is the one device of its type. A generation step makes each session rebind
// at its next sync.
xrt_result_t roles(xrt_system_devices *xsysd, xrt_system_roles *out) {
    xrt_result_t ret = sim.originalRoles(xsysd, out);
    if (ret != XRT_SUCCESS) return ret;
    int m = mode();
    const bool sense = (m & CONTROLLERS) && (m & KIND) == SENSE;
    m = (m & (CONTROLLERS | HANDS | ONE | PAD)) | (sense ? SENSE : 0);
    if (!(m & CONTROLLERS)) m &= ~ONE;
    std::lock_guard<std::mutex> lock(sim.mutex);
    if (m != sim.assigned) {
        sim.assigned = m;
        ++sim.generation;
    }
    for (int hand = 0; hand < 2; ++hand) {
        const bool held = (m & CONTROLLERS) && (hand || !(m & ONE));
        (hand ? out->right : out->left) = held        ? sim.index[(sense ? 4 : 0) + hand]
                                          : m & HANDS ? sim.index[2 + hand]
                                                      : int32_t(XRT_DEVICE_ROLE_UNASSIGNED);
    }
    out->gamepad = m & PAD ? sim.index[6] : int32_t(XRT_DEVICE_ROLE_UNASSIGNED);
    out->generation_id = sim.generation;
    return XRT_SUCCESS;
}
} // namespace

extern "C" int pacific_sim_create(xrt_device *head, xrt_device **out) {
#ifndef __ANDROID__
    // For the host check only, which must not depend on a file under /data.
    // The device build does not read the environment.
    static char named[1024];
    const char *name = getenv("PACIFIC_SIM_FILE");
    if (name && strlen(name) < sizeof(named)) sim.file = strcpy(named, name);
    else if (name) WARN("PACIFIC_SIM_FILE is too long and is not used");
#endif
    int why = 0;
    bool property = false;
    const int m = atStart(sim.file, &why, &property);
    char fileSays[40] = "valid";
    if (why > 0) snprintf(fileSays, sizeof(fileSays), "not usable (errno %d)", why);
    if (why < 0) snprintf(fileSays, sizeof(fileSays), "not usable (not 0-%d)", top);
    // Both texts take the range from the parser's own limit, so a wider range is one edit.
    char propertySays[40] = "valid";
    if (!property) snprintf(propertySays, sizeof(propertySays), "unset or not 0-%d", top);
    // Said once at every service start, whatever the two sources hold. Who can write the file: its
    // owner, root, and whoever may write its directory. Who can set a debug. property: the adb shell
    // and system apps under enforcing policy, any process on a permissive image.
    WARN("PACIFIC_SIM build, not for release: whoever can write %s or set debug.pacific.sim scripts the head "
         "and input of every session (the file: its owner, root and whoever can write its directory; the "
         "property: adb shell and system apps, any process when SELinux is permissive). At start: file %s, "
         "property %s, mode source %s, scripted devices %s",
         sim.file, fileSays, propertySays, m < 0 ? "none" : sourceName[sourceOf(m)],
         m < 0 ? "absent until the service restarts" : "present");
    if (m < 0) return 0;
    sim.current = modeOf(m);
    sim.source = sourceOf(m);
    sim.polled = monotonic();
    u_tracking_origin_init(&sim.origin, XRT_TRACKING_TYPE_OTHER, "Pacific script");
    sim.originalPose = head->get_tracked_pose;
    sim.originalViews = head->get_view_poses;
    head->get_tracked_pose = [](xrt_device *d, xrt_input_name name, int64_t t, xrt_space_relation *r) {
        xrt_result_t ret = sim.originalPose(d, name, t, r);
        if (ret == XRT_SUCCESS) place(r, t);
        return ret;
    };
    head->get_view_poses = [](xrt_device *d, const xrt_vec3 *ipd, int64_t t, xrt_view_type view, uint32_t n,
                              xrt_space_relation *r, xrt_fov *fov, xrt_pose *poses) {
        xrt_result_t ret = sim.originalViews(d, ipd, t, view, n, r, fov, poses);
        if (ret == XRT_SUCCESS) place(r, t);
        return ret;
    };
    // Static for the life of the service. The per-frame flag is what moves.
    head->supported.position_tracking = true;
    for (int i = 0; i < PARTS; ++i) out[i] = &(sim.part[i] = create(i))->base;
    NOTE("mode=%d source=%s", modeOf(m), sourceName[sim.source]);
    return PARTS;
}

extern "C" void pacific_sim_attach(xrt_system_devices *xsysd) {
    if (!sim.originalPose) return;
    for (int i = 0; i < PARTS; ++i) {
        sim.index[i] = XRT_DEVICE_ROLE_UNASSIGNED;
        for (uint32_t k = 0; k < xsysd->static_xdev_count; ++k) {
            if (xsysd->static_xdevs[k] == &sim.part[i]->base) sim.index[i] = int32_t(k);
        }
    }
    sim.originalRoles = xsysd->get_roles;
    xsysd->get_roles = roles;
}
