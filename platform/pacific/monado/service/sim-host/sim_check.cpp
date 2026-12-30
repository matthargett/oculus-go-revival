// SPDX-License-Identifier: MIT
// OpenXR client check for the scripted devices. Its input has the shape of
// Chromium's OpenXR back end at the browser's pin, b8b3d567 (read:
// device/vr/openxr/openxr_controller.cc:195-252, 273-324, 413-460, 646-715 and
// openxr_input_helper.cc:144, 195-207): one action set per hand, the actions
// of ten buttons and two axes made without subaction paths, a boolean press,
// a float value and a boolean touch action per button, bindings suggested
// once per profile for both hands, both sets synchronised with a null
// subaction path, and an input source only while the trigger button has an
// active action. It suggests each of Chromium's twelve profiles whose
// extension the runtime lists, with Chromium's bindings, and nothing on
// /user/gamepad, as Chromium suggests nothing there. Loads the runtime
// library directly.
//
//   sim_check LIBRARY off                  the driver must be as in an ordinary build
//   sim_check LIBRARY on STEER             every mode and change, written to STEER
//   sim_check LIBRARY patched STEER        the same client with what three browser changes would add
//   sim_check LIBRARY edges FILE PROPERTY  a start on the file: the property is never read after it
//   sim_check LIBRARY late FILE PROPERTY   a start on the property: a file written later is never read
//
// STEER, FILE and PROPERTY are the paths the runtime was given for its mode
// file (PACIFIC_SIM_FILE) and its property stand-in (PACIFIC_SIM_PROPERTY).
//
// "patched" is no browser that exists. It adds a PS VR2 Sense profile behind
// XR_MNDX_psvr2_interaction, an action set for /user/gamepad with the Xbox
// profile, a haptic output per hand, and the gamepad's orientation through
// XR_MNDX_xdev_space. Those bindings are this file's own choice. They show
// what the runtime gives a client that asks.
#define XR_USE_TIMESPEC 1
#include <time.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>
#include <openxr/XR_MNDX_xdev_space.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

static int failures;
#define CHECK(cond, ...) \
    do { \
        if (!(cond)) { \
            ++failures; \
            printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)
#define XR(call) \
    do { \
        XrResult r_ = (call); \
        if (XR_FAILED(r_)) { \
            printf("FATAL %s = %d\n", #call, r_); \
            exit(2); \
        } \
    } while (0)

static PFN_xrGetInstanceProcAddr gipa;
static XrInstance instance;
template <typename F> static F fn(const char *name) {
    PFN_xrVoidFunction f = nullptr;
    if (XR_FAILED(gipa(instance, name, &f)) || !f) {
        printf("FATAL no %s\n", name);
        exit(2);
    }
    return reinterpret_cast<F>(f);
}
#define CALL(name) fn<PFN_##name>(#name)

// Chromium's ten buttons (openxr_interaction_profiles.h:27-39). UPPER and LOWER are its kButton1 and
// kButton2: x and y on the left, a and b on the right.
enum Button { TRIGGER, SQUEEZE, TRACKPAD, THUMBSTICK, THUMBREST, UPPER, LOWER, GRASP, SHOULDER, MENU, BUTTONS };
enum Kind { PRESS, VALUE, TOUCH, KINDS };
static const char *const buttonName[BUTTONS] = {"trigger",      "squeeze",      "trackpad", "thumbstick", "thumbrest",
                                                "upper_button", "lower_button", "grasp",    "shoulder",   "menu"};
static const char *const kindName[KINDS] = {"press", "value", "touch"};
static const char *const handName[2] = {"left", "right"};

// The gamepad's controls, for the patched client only. The first fourteen are in groups of four, four,
// two and two, of which the script never holds two at once.
enum PadButton { PAD_A, PAD_B, PAD_X, PAD_Y, PAD_UP, PAD_RIGHT, PAD_DOWN, PAD_LEFT, PAD_SHOULDER_LEFT,
                 PAD_SHOULDER_RIGHT, PAD_STICK_LEFT, PAD_STICK_RIGHT, PAD_MENU, PAD_VIEW, PAD_BUTTONS };
static const char *const padButtonName[PAD_BUTTONS] = {"a", "b", "x", "y", "dpad_up", "dpad_right", "dpad_down",
                                                       "dpad_left", "shoulder_left", "shoulder_right",
                                                       "thumbstick_left", "thumbstick_right", "menu", "view"};
static const char *const padSide[2] = {"left", "right"};
static const char *const padHapticName[4] = {"haptic_left", "haptic_right", "haptic_left_trigger",
                                             "haptic_right_trigger"};

static bool patched;
static XrSession session;
static XrPath hands[2], gamepad;
static XrActionSet actionSet[2], padSet;
static XrAction button[2][BUTTONS][KINDS], stickAction[2], trackpadAction[2], gripAction[2], aimAction[2];
static XrAction handHaptic[2], padButton[PAD_BUTTONS], padTrigger[2], padStick[2], padHaptic[4];
static XrSpace local, floorSpace, view, grip[2], aim[2], padSpace;
static XrHandTrackerEXT tracker[2];
static int profileEvents;
static XrSessionState state = XR_SESSION_STATE_UNKNOWN;

static XrPath path(const char *s) {
    XrPath p;
    XR(CALL(xrStringToPath)(instance, s, &p));
    return p;
}
static std::string str(XrPath p) {
    if (p == XR_NULL_PATH) return "none";
    char buf[XR_MAX_PATH_LENGTH];
    uint32_t n = 0;
    XR(CALL(xrPathToString)(instance, p, sizeof(buf), &n, buf));
    return buf;
}
static XrTime now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    XrTime t;
    XR(CALL(xrConvertTimespecTimeToTimeKHR)(instance, &ts, &t));
    // A predicted display time, as an application asks. The head reports
    // tracking only from its newest sample to two periods ahead.
    return t + 10000000;
}
static void poll() {
    XrEventDataBuffer e{XR_TYPE_EVENT_DATA_BUFFER};
    while (CALL(xrPollEvent)(instance, &e) == XR_SUCCESS) {
        if (e.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED) ++profileEvents;
        if (e.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
            state = reinterpret_cast<XrEventDataSessionStateChanged *>(&e)->state;
        e = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}
static XrResult syncActions() {
    XrActiveActionSet active[3] = {{actionSet[0], XR_NULL_PATH}, {actionSet[1], XR_NULL_PATH}, {padSet, XR_NULL_PATH}};
    XrActionsSyncInfo info{XR_TYPE_ACTIONS_SYNC_INFO, nullptr, patched ? 3u : 2u, active};
    XrResult r = CALL(xrSyncActions)(session, &info);
    poll();
    return r;
}

// The component paths Chromium binds, by profile, restated from its table (read: Chromium b8b3d567,
// device/vr/openxr/openxr_interaction_profiles.cc:165-222 for the three Touch profiles and 227-545 for
// the rest; the profile paths from openxr_interaction_profile_paths.h:10-33). hand is 0 or 1 for a
// binding only that hand's set gets, -1 for both. A button's press action is boolean even where its
// path is a float, as the trigger's is.
struct Bind {
    int hand;
    Button b;
    Kind k;
    const char *path;
};
struct Profile {
    const char *path, *extension;  // The extension Chromium wants listed before it suggests the profile.
    std::vector<Bind> binds;
    bool trackpad, stick, haptic;  // The two axes, and whether the profile has /output/haptic.
};
static const std::vector<Bind> motionBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/value"},     {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, SQUEEZE, PRESS, "/input/squeeze/click"},     {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"},
    {-1, TRACKPAD, PRESS, "/input/trackpad/click"},   {-1, TRACKPAD, TOUCH, "/input/trackpad/touch"}};
static const std::vector<Bind> simpleBinds = {{-1, TRIGGER, PRESS, "/input/select/click"}};
static const std::vector<Bind> touchBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/value"},    {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, TRIGGER, TOUCH, "/input/trigger/touch"},    {-1, SQUEEZE, PRESS, "/input/squeeze/value"},
    {-1, SQUEEZE, VALUE, "/input/squeeze/value"},    {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"},
    {-1, THUMBSTICK, TOUCH, "/input/thumbstick/touch"}, {-1, THUMBREST, TOUCH, "/input/thumbrest/touch"},
    {0, UPPER, PRESS, "/input/x/click"},             {0, UPPER, TOUCH, "/input/x/touch"},
    {0, LOWER, PRESS, "/input/y/click"},             {0, LOWER, TOUCH, "/input/y/touch"},
    {0, MENU, PRESS, "/input/menu/click"},           {1, UPPER, PRESS, "/input/a/click"},
    {1, UPPER, TOUCH, "/input/a/touch"},             {1, LOWER, PRESS, "/input/b/click"},
    {1, LOWER, TOUCH, "/input/b/touch"}};
static const std::vector<Bind> indexBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/click"},    {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, TRIGGER, TOUCH, "/input/trigger/touch"},    {-1, SQUEEZE, PRESS, "/input/squeeze/value"},
    {-1, SQUEEZE, VALUE, "/input/squeeze/force"},    {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"},
    {-1, THUMBSTICK, TOUCH, "/input/thumbstick/touch"}, {-1, TRACKPAD, TOUCH, "/input/trackpad/touch"},
    {-1, TRACKPAD, VALUE, "/input/trackpad/force"},  {-1, UPPER, PRESS, "/input/a/click"},
    {-1, UPPER, TOUCH, "/input/a/touch"}};
static const std::vector<Bind> viveBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/click"},   {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, SQUEEZE, PRESS, "/input/squeeze/click"},   {-1, TRACKPAD, PRESS, "/input/trackpad/click"},
    {-1, TRACKPAD, TOUCH, "/input/trackpad/touch"}};
static const std::vector<Bind> reverbBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/value"},   {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, SQUEEZE, PRESS, "/input/squeeze/value"},   {-1, SQUEEZE, VALUE, "/input/squeeze/value"},
    {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"}, {0, UPPER, PRESS, "/input/x/click"},
    {0, LOWER, PRESS, "/input/y/click"},            {1, UPPER, PRESS, "/input/a/click"},
    {1, LOWER, PRESS, "/input/b/click"}};
static const std::vector<Bind> graspBinds = {{-1, TRIGGER, PRESS, "/input/select/value"},
                                             {-1, TRIGGER, VALUE, "/input/select/value"},
                                             {-1, GRASP, PRESS, "/input/squeeze/value"},
                                             {-1, GRASP, VALUE, "/input/squeeze/value"}};
static const std::vector<Bind> cosmosBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/value"},   {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, SQUEEZE, PRESS, "/input/squeeze/click"},   {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"},
    {-1, THUMBSTICK, TOUCH, "/input/thumbstick/touch"}, {-1, SHOULDER, PRESS, "/input/shoulder/click"},
    {0, UPPER, PRESS, "/input/x/click"},            {0, LOWER, PRESS, "/input/y/click"},
    {1, UPPER, PRESS, "/input/a/click"},            {1, LOWER, PRESS, "/input/b/click"}};
static const std::vector<Bind> bareBinds = {{-1, TRIGGER, PRESS, "/input/pinch_ext/value"},
                                            {-1, TRIGGER, VALUE, "/input/pinch_ext/value"},
                                            {-1, GRASP, PRESS, "/input/grasp_ext/value"},
                                            {-1, GRASP, VALUE, "/input/grasp_ext/value"}};
// Not Chromium's: no browser binds this profile. The Touch table's buttons on the paths Monado gives the
// profile (bindings.json:4278 at the pin), where the squeeze is a click and no thumb rest or menu exists.
static const std::vector<Bind> senseBinds = {
    {-1, TRIGGER, PRESS, "/input/trigger/value"},    {-1, TRIGGER, VALUE, "/input/trigger/value"},
    {-1, TRIGGER, TOUCH, "/input/trigger/touch"},    {-1, SQUEEZE, PRESS, "/input/squeeze/click"},
    {-1, SQUEEZE, TOUCH, "/input/squeeze/touch"},    {-1, THUMBSTICK, PRESS, "/input/thumbstick/click"},
    {-1, THUMBSTICK, TOUCH, "/input/thumbstick/touch"}, {0, UPPER, PRESS, "/input/square_mndx/click"},
    {0, UPPER, TOUCH, "/input/square_mndx/touch"},   {0, LOWER, PRESS, "/input/triangle_mndx/click"},
    {0, LOWER, TOUCH, "/input/triangle_mndx/touch"}, {1, UPPER, PRESS, "/input/cross_mndx/click"},
    {1, UPPER, TOUCH, "/input/cross_mndx/touch"},    {1, LOWER, PRESS, "/input/circle_mndx/click"},
    {1, LOWER, TOUCH, "/input/circle_mndx/touch"}};

static const char *touch = "/interaction_profiles/oculus/touch_controller";
static const char *bare = "/interaction_profiles/ext/hand_interaction_ext";
static const char *sense = "/interaction_profiles/mndx/pssense_controller_mndx";
static const char *xbox = "/interaction_profiles/microsoft/xbox_controller";
// Chromium's twelve, in its table's order.
static const std::vector<Profile> chromium = {
    {"/interaction_profiles/microsoft/motion_controller", "", motionBinds, true, true, true},
    {"/interaction_profiles/samsung/odyssey_controller", "XR_EXT_samsung_odyssey_controller", motionBinds, true, true,
     true},
    {"/interaction_profiles/khr/simple_controller", "", simpleBinds, false, false, true},
    {touch, "", touchBinds, false, true, true},
    {"/interaction_profiles/meta/touch_controller_plus", "XR_META_touch_controller_plus", touchBinds, false, true,
     true},
    {"/interaction_profiles/facebook/touch_controller_pro", "XR_FB_touch_controller_pro", touchBinds, false, true,
     true},
    {"/interaction_profiles/valve/index_controller", "", indexBinds, true, true, true},
    {"/interaction_profiles/htc/vive_controller", "", viveBinds, true, false, true},
    {"/interaction_profiles/hp/mixed_reality_controller", "XR_EXT_hp_mixed_reality_controller", reverbBinds, false,
     true, true},
    {"/interaction_profiles/microsoft/hand_interaction", "XR_MSFT_hand_interaction", graspBinds, false, false,
     false},
    {"/interaction_profiles/htc/vive_cosmos_controller", "XR_HTC_vive_cosmos_controller_interaction", cosmosBinds,
     false, true, true},
    {bare, "XR_EXT_hand_interaction", bareBinds, false, false, false}};
static const Profile senseProfile = {sense, "XR_MNDX_psvr2_interaction", senseBinds, false, true, true};

// One call per profile with the bindings of both hands, as Chromium collects them. A refusal is fatal
// here because it is fatal to Chromium's input.
static void suggest(const Profile &profile) {
    std::vector<XrActionSuggestedBinding> b;
    for (int h = 0; h < 2; ++h) {
        const std::string top = std::string("/user/hand/") + handName[h];
        b.push_back({gripAction[h], path((top + "/input/grip/pose").c_str())});
        b.push_back({aimAction[h], path((top + "/input/aim/pose").c_str())});
        for (const Bind &m : profile.binds) {
            if (m.hand < 0 || m.hand == h) b.push_back({button[h][m.b][m.k], path((top + m.path).c_str())});
        }
        if (profile.trackpad) b.push_back({trackpadAction[h], path((top + "/input/trackpad").c_str())});
        if (profile.stick) b.push_back({stickAction[h], path((top + "/input/thumbstick").c_str())});
        if (patched && profile.haptic) b.push_back({handHaptic[h], path((top + "/output/haptic").c_str())});
    }
    XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, path(profile.path),
                                           uint32_t(b.size()), b.data()};
    XrResult r = CALL(xrSuggestInteractionProfileBindings)(instance, &s);
    printf("suggest %s: %zu bindings, result %d\n", profile.path, b.size(), r);
    XR(r);
}

// Chromium's reading of one button (openxr_controller.cc:413-460): there is a button when any of its three
// actions is active, and a missing press, touch or value is made up from the others.
struct Pressed {
    bool present, pressed, touched;
    float value;
};
static Pressed read(int h, Button b) {
    Pressed p{};
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, button[h][b][PRESS], XR_NULL_PATH};
    XrActionStateBoolean press{XR_TYPE_ACTION_STATE_BOOLEAN}, touch{XR_TYPE_ACTION_STATE_BOOLEAN};
    XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT};
    const bool hasPress = XR_SUCCEEDED(CALL(xrGetActionStateBoolean)(session, &get, &press)) && press.isActive;
    get.action = button[h][b][TOUCH];
    const bool hasTouch = XR_SUCCEEDED(CALL(xrGetActionStateBoolean)(session, &get, &touch)) && touch.isActive;
    get.action = button[h][b][VALUE];
    const bool hasValue = XR_SUCCEEDED(CALL(xrGetActionStateFloat)(session, &get, &value)) && value.isActive;
    p.present = hasPress || hasTouch || hasValue;
    p.pressed = hasPress && press.currentState;
    p.touched = hasTouch ? touch.currentState : p.pressed;
    p.value = hasValue ? value.currentState : p.pressed ? 1 : 0;
    return p;
}
// Which of Chromium's ten buttons a hand has, as a bit each. Chromium builds a source's gamepad from them
// (openxr_controller.cc:472-548): trigger, squeeze, a place for the trackpad, thumbstick, then those of
// the two face buttons, thumb rest, grasp and shoulder that are there.
static unsigned buttonsOf(int h) {
    unsigned bits = 0;
    for (int b = 0; b < BUTTONS; ++b) bits |= unsigned(read(h, Button(b)).present) << b;
    return bits;
}
static std::string names(unsigned bits) {
    std::string out;
    for (int b = 0; b < BUTTONS; ++b) {
        if (bits >> b & 1) out += (out.empty() ? "" : " ") + std::string(buttonName[b]);
    }
    return out.empty() ? "none" : out;
}
static XrSpace reference(XrReferenceSpaceType type) {
    XrReferenceSpaceCreateInfo info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO, nullptr, type, {{0, 0, 0, 1}, {0, 0, 0}}};
    XrSpace s;
    XR(CALL(xrCreateReferenceSpace)(session, &info, &s));
    return s;
}

// A space as Chromium locates a grip: in LOCAL, with the velocity chained (openxr_controller.cc:43-47,
// 617-620).
struct Located {
    XrSpaceLocation at;
    XrSpaceVelocity speed;
};
static Located locate(XrSpace space, XrSpace base, XrTime t) {
    Located l{{XR_TYPE_SPACE_LOCATION}, {XR_TYPE_SPACE_VELOCITY}};
    l.at.next = &l.speed;
    XR(CALL(xrLocateSpace)(space, base, t, &l.at));
    l.at.next = nullptr;
    return l;
}
// The angular velocity that turns one orientation into the other in the given time, in the base's axes.
static XrVector3f spin(const XrQuaternionf &a, const XrQuaternionf &b, double seconds) {
    // b times the conjugate of a.
    double x = -b.w * a.x + b.x * a.w - b.y * a.z + b.z * a.y, y = -b.w * a.y + b.x * a.z + b.y * a.w - b.z * a.x,
           z = -b.w * a.z - b.x * a.y + b.y * a.x + b.z * a.w, w = b.w * a.w + b.x * a.x + b.y * a.y + b.z * a.z;
    if (w < 0) x = -x, y = -y, z = -z, w = -w;
    const double length = std::sqrt(x * x + y * y + z * z);
    const double scale = length > 1e-12 ? 2 * std::atan2(length, w) / length / seconds : 0;
    return {float(x * scale), float(y * scale), float(z * scale)};
}
static float apart(const XrVector3f &a, const XrVector3f &b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
static const XrDuration spinStep = 2000000;
// How far the angular velocity a space reports is from the turn of its own orientation over 2 ms.
static float spinError(XrSpace space, XrTime t, const Located &at) {
    const Located later = locate(space, local, t + spinStep);
    return apart(at.speed.angularVelocity, spin(at.at.pose.orientation, later.at.pose.orientation, spinStep * 1e-9));
}

struct Seen {
    std::string profile[2], padProfile;
    // selectActive is Chromium's test for an input source: the trigger button is there.
    bool selectActive[2], selectPressed[2], squeeze[2], grasp[2], stick[2], menu[2], jointsActive[2];
    float select[2];
    Pressed trigger[2], squeezed[2], upper[2], lower[2], stickButton[2];
    XrVector2f axis[2];
    XrSpaceLocation gripInView[2], gripInFloor[2], viewInFloor, viewInLocal;
    Located gripInLocal[2];
    int distinct[2];
    XrTime at;
};

static Seen observe() {
    Seen s{};
    XrTime t = s.at = now();
    for (int h = 0; h < 2; ++h) {
        XrInteractionProfileState p{XR_TYPE_INTERACTION_PROFILE_STATE};
        XR(CALL(xrGetCurrentInteractionProfile)(session, hands[h], &p));
        s.profile[h] = str(p.interactionProfile);
        const Pressed trigger = s.trigger[h] = read(h, TRIGGER);
        s.selectActive[h] = trigger.present;
        s.selectPressed[h] = trigger.pressed;
        s.select[h] = trigger.value;
        s.squeeze[h] = (s.squeezed[h] = read(h, SQUEEZE)).present;
        s.grasp[h] = read(h, GRASP).present;
        s.menu[h] = read(h, MENU).pressed;
        s.upper[h] = read(h, UPPER);
        s.lower[h] = read(h, LOWER);
        s.stickButton[h] = read(h, THUMBSTICK);
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, stickAction[h], XR_NULL_PATH};
        XrActionStateVector2f axis{XR_TYPE_ACTION_STATE_VECTOR2F};
        XR(CALL(xrGetActionStateVector2f)(session, &get, &axis));
        s.stick[h] = axis.isActive;
        s.axis[h] = axis.currentState;
        s.gripInView[h] = {XR_TYPE_SPACE_LOCATION};
        XR(CALL(xrLocateSpace)(grip[h], view, t, &s.gripInView[h]));
        s.gripInFloor[h] = {XR_TYPE_SPACE_LOCATION};
        XR(CALL(xrLocateSpace)(grip[h], floorSpace, t, &s.gripInFloor[h]));
        s.gripInLocal[h] = locate(grip[h], local, t);
        if (tracker[h]) {
            XrHandJointLocationEXT joint[XR_HAND_JOINT_COUNT_EXT];
            XrHandJointLocationsEXT loc{XR_TYPE_HAND_JOINT_LOCATIONS_EXT, nullptr, XR_FALSE, XR_HAND_JOINT_COUNT_EXT,
                                        joint};
            XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT, nullptr, floorSpace, t};
            XR(CALL(xrLocateHandJointsEXT)(tracker[h], &info, &loc));
            s.jointsActive[h] = loc.isActive;
            // Chromium rejects a hand whose consecutive joints coincide or are not located.
            for (int j = 1; loc.isActive && j < XR_HAND_JOINT_COUNT_EXT; ++j) {
                const XrVector3f &a = joint[j - 1].pose.position, &b = joint[j].pose.position;
                const bool located = (joint[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
                                     (joint[j].locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
                if (located && std::hypot(a.x - b.x, a.y - b.y, a.z - b.z) > 1e-4f) ++s.distinct[h];
            }
        }
    }
    XrInteractionProfileState p{XR_TYPE_INTERACTION_PROFILE_STATE};
    XR(CALL(xrGetCurrentInteractionProfile)(session, gamepad, &p));
    s.padProfile = str(p.interactionProfile);
    s.viewInFloor = {XR_TYPE_SPACE_LOCATION};
    XR(CALL(xrLocateSpace)(view, floorSpace, t, &s.viewInFloor));
    s.viewInLocal = {XR_TYPE_SPACE_LOCATION};
    XR(CALL(xrLocateSpace)(view, local, t, &s.viewInLocal));
    return s;
}

// The gamepad as the patched client reads it. Every action is active or none is.
struct Pad {
    int active;
    bool down[PAD_BUTTONS];
    float trigger[2];
    XrVector2f stick[2];
};
static Pad readPad() {
    Pad p{};
    for (int b = 0; b < PAD_BUTTONS; ++b) {
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, padButton[b], XR_NULL_PATH};
        XrActionStateBoolean v{XR_TYPE_ACTION_STATE_BOOLEAN};
        XR(CALL(xrGetActionStateBoolean)(session, &get, &v));
        p.active += !!v.isActive;
        p.down[b] = v.isActive && v.currentState;
    }
    for (int i = 0; i < 2; ++i) {
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, padTrigger[i], XR_NULL_PATH};
        XrActionStateFloat v{XR_TYPE_ACTION_STATE_FLOAT};
        XR(CALL(xrGetActionStateFloat)(session, &get, &v));
        p.active += !!v.isActive;
        p.trigger[i] = v.currentState;
        get.action = padStick[i];
        XrActionStateVector2f axis{XR_TYPE_ACTION_STATE_VECTOR2F};
        XR(CALL(xrGetActionStateVector2f)(session, &get, &axis));
        p.active += !!axis.isActive;
        p.stick[i] = axis.currentState;
    }
    return p;
}
enum { PAD_ACTIONS = PAD_BUTTONS + 4 };

// The switch under test. On the device this is the operator's write of sim-mode.new, chmod and mv over
// sim-mode, or toolbox setprop debug.pacific.sim N. Renamed into place, so a reader never finds the
// value half written, as a property never is.
static std::string steer;
static void store(const std::string &name, int mode) {
    const std::string next = name + ".new";
    FILE *f = fopen(next.c_str(), "w");
    if (!f) exit(2);
    fprintf(f, "%d\n", mode);
    fclose(f);
    if (rename(next.c_str(), name.c_str())) exit(2);
}
// The two halves of a rewrite in place, as echo N > sim-mode does it: the file is empty in between.
static void cut(const std::string &name) {
    const int fd = open(name.c_str(), O_WRONLY | O_TRUNC);
    if (fd < 0 || close(fd)) exit(2);
}
static void fill(const std::string &name, int mode) {
    const std::string text = std::to_string(mode) + "\n";
    const int fd = open(name.c_str(), O_WRONLY);
    if (fd < 0 || write(fd, text.data(), text.size()) != ssize_t(text.size()) || close(fd)) exit(2);
}
static void drop(const std::string &name) {
    if (unlink(name.c_str())) exit(2);
}

// What holds a hand's role: 2 a controller, 4 a bare hand, 0 nothing. With bit 8 the left controller is absent.
static int kindOf(int mode, int hand) {
    if ((mode & 2) && (hand || !(mode & 8))) return 2;
    return mode & 4;
}
// Bits 16, 32 and 64 say what the controllers are. Only 16 alone is a PS VR2 Sense. The other values
// are kept for further kinds and give a Touch.
static bool senseHeld(int mode) { return (mode & 112) == 16; }
// The interaction profile a path reports under this client's suggestions, as a number: 0 none, 2 Touch,
// 4 hand interaction, 6 the Sense's own, 8 the Xbox profile. Under Chromium's suggestions a Sense
// reports Touch and the gamepad nothing. path is 0 or 1 for a hand, 2 for /user/gamepad.
static int reported(int mode, int path) {
    if (path == 2) return patched && (mode & 128) ? 8 : 0;
    const int kind = kindOf(mode, path);
    return kind == 2 && patched && senseHeld(mode) ? 6 : kind;
}
// What each path reported last while something held it. Monado keeps that when the device goes away.
static int latched[3];

// The modes this run wrote, and how many of them the runtime must have logged as a change.
static int written, changes, current;
static void write(int mode) {
    store(steer, mode);
    ++written;
    changes += mode != current;
    current = mode;
}

// The whole of what a session must see in one mode, once the runtime has polled it.
static void expect(int mode, int previous) {
    const int before = profileEvents;
    for (int i = 0; i < 3; ++i) {
        XrResult r = syncActions();
        CHECK(r == XR_SUCCESS, "sync %d", r);
        usleep(15000);
    }
    Seen s = observe();
    const bool six = mode & 1;
    const uint64_t tracked = XR_SPACE_LOCATION_POSITION_TRACKED_BIT, valid = XR_SPACE_LOCATION_POSITION_VALID_BIT;
    const auto brief = [](const std::string &p) { return p.substr(p.rfind('/') + 1); };
    const auto turning = [&](int h) {
        return !!(s.gripInLocal[h].speed.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT);
    };
    printf("mode %2d: profile=%s/%s select=%d/%d joints=%d/%d view y=%.2f local y=%.2f tracked=%d grip flags=%llx/%llx "
           "gripInView=(%.2f %.2f %.2f) events=%d stick=%.2f/%.2f spin=%d/%d pad=%s\n",
           mode, brief(s.profile[0]).c_str(), brief(s.profile[1]).c_str(), s.selectActive[0], s.selectActive[1],
           s.jointsActive[0], s.jointsActive[1], s.viewInFloor.pose.position.y, s.viewInLocal.pose.position.y,
           !!(s.viewInFloor.locationFlags & tracked), (unsigned long long)s.gripInFloor[0].locationFlags,
           (unsigned long long)s.gripInFloor[1].locationFlags, s.gripInView[1].pose.position.x,
           s.gripInView[1].pose.position.y, s.gripInView[1].pose.position.z, profileEvents - before,
           std::hypot(s.axis[0].x, s.axis[0].y), std::hypot(s.axis[1].x, s.axis[1].y), turning(0), turning(1),
           brief(s.padProfile).c_str());

    CHECK(s.viewInFloor.locationFlags & valid, "head position valid");
    CHECK(!!(s.viewInFloor.locationFlags & tracked) == six, "head position tracked follows 6DoF");
    CHECK(s.viewInFloor.locationFlags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT, "head orientation tracked");
    CHECK(std::fabs(s.viewInFloor.pose.position.y - 1.6f) < .06f, "eye height %f", s.viewInFloor.pose.position.y);
    if (!six) CHECK(std::fabs(s.viewInLocal.pose.position.y) < .06f, "local y %f", s.viewInLocal.pose.position.y);
    for (int h = 0; h < 2; ++h) {
        const int kind = kindOf(mode, h);
        const bool controllers = kind == 2, bareHands = kind == 4, source = kind != 0;
        const bool held = controllers && senseHeld(mode);  // A Sense, whatever profile it reports.
        CHECK(s.selectActive[h] == source, "hand %d select active", h);
        // A controller has Chromium's squeeze button and thumbstick, a bare hand its grasp button.
        CHECK(s.squeeze[h] == controllers && s.stick[h] == controllers, "hand %d squeeze %d stick %d", h, s.squeeze[h],
              s.stick[h]);
        CHECK(s.grasp[h] == bareHands, "hand %d grasp %d", h, s.grasp[h]);
        // Chromium ends the session when a menu button is pressed (openxr_input_helper.cc:129-135).
        CHECK(!s.menu[h], "hand %d menu pressed", h);
        CHECK(s.jointsActive[h] == !!(mode & 4), "hand %d joints active", h);
        if (mode & 4) CHECK(s.distinct[h] == XR_HAND_JOINT_COUNT_EXT - 1, "hand %d distinct %d", h, s.distinct[h]);
        const uint64_t f = s.gripInFloor[h].locationFlags;
        if (source) {
            const int id = reported(mode, h);
            CHECK(s.profile[h] == (id == 6 ? sense : id == 2 ? touch : bare), "hand %d profile %s", h,
                  s.profile[h].c_str());
            CHECK((f & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT) && (f & valid), "hand %d grip located", h);
            CHECK(!!(f & tracked) == (bareHands || six), "hand %d grip position tracked", h);
            // In front of the viewer whatever the heading.
            const XrVector3f &p = s.gripInView[h].pose.position;
            const float side = h ? .2f : -.2f;
            CHECK(p.z < -.3f && p.z > -.6f && std::fabs(p.x - side) < .1f && std::fabs(p.y + .3f) < .1f,
                  "hand %d grip in view (%f %f %f)", h, p.x, p.y, p.z);
            // Which device it is, where the profile does not say: a Sense's thumbstick is at full
            // deflection and its grip has an angular velocity, a Touch's is at 0.3 and has none. A
            // position path is all either of them reports beyond that, so no linear velocity.
            const XrSpaceVelocityFlags v = s.gripInLocal[h].speed.velocityFlags;
            CHECK(!!(v & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT) == held, "hand %d grip velocity flags %llx", h,
                  (unsigned long long)v);
            CHECK(!(v & XR_SPACE_VELOCITY_LINEAR_VALID_BIT), "hand %d grip linear velocity", h);
            if (controllers) {
                const float deflection = std::hypot(s.axis[h].x, s.axis[h].y);
                CHECK(std::fabs(deflection - (held ? 1 : .3f)) < .02f, "hand %d thumbstick at %f", h, deflection);
                CHECK(s.upper[h].present && s.lower[h].present && s.stickButton[h].present, "hand %d face buttons", h);
            }
            if (held) {
                const float off = spinError(grip[h], s.at, s.gripInLocal[h]);
                CHECK(off < .01f, "hand %d angular velocity is %f rad/s from the turn of its pose", h, off);
            }
        } else {
            CHECK(!(f & valid), "hand %d grip not located without a source", h);
        }
    }
    // The profile a Sense is bound to under this client's suggestions, said once: it is what a page's
    // input source is made from.
    // Then the buttons each kind of controller gives this client, which decide the length of the page's
    // button list: Monado's rebinding from Touch gives a Sense no thumb rest, and the left hand's menu
    // action the Sense's PS button.
    static bool told[2];
    if (kindOf(mode, 0) == 2 && !told[senseHeld(mode)]) {
        const bool held = told[senseHeld(mode)] = true, sensed = senseHeld(mode);
        const unsigned left = buttonsOf(0), right = buttonsOf(1);
        const char *under = patched ? "the patched client's suggestions" : "Chromium's suggestions";
        if (sensed)
            printf("mode %d: a PS VR2 Sense pair reports %s and %s under %s\n", mode, s.profile[0].c_str(),
                   s.profile[1].c_str(), under);
        printf("mode %d: a %s pair has the buttons: left %s; right %s\n", mode, sensed ? "PS VR2 Sense" : "Touch",
               names(left).c_str(), names(right).c_str());
        const unsigned common = 1 << TRIGGER | 1 << SQUEEZE | 1 << THUMBSTICK | 1 << UPPER | 1 << LOWER;
        const unsigned rest = sensed ? 0 : 1 << THUMBREST;
        // The patched client's Sense bindings have no menu. Every other profile has one on the left.
        const unsigned menu = sensed && patched ? 0 : 1 << MENU;
        CHECK(held && left == (common | rest | menu) && right == (common | rest), "buttons %x and %x in mode %d", left,
              right, mode);
    }
    // Chromium suggests nothing on /user/gamepad, so a gamepad in that role gives its client no profile
    // there, in any mode. The patched client gets the Xbox profile from the first time the role is held.
    if (!patched) CHECK(s.padProfile == "none", "gamepad profile %s", s.padProfile.c_str());
    if (patched) {
        const Pad pad = readPad();
        const bool there = mode & 128;
        CHECK(pad.active == (there ? PAD_ACTIONS : 0), "%d gamepad actions active in mode %d", pad.active, mode);
        CHECK(s.padProfile == (there || latched[2] ? xbox : "none"), "gamepad profile %s", s.padProfile.c_str());
        CHECK(!pad.down[PAD_MENU] && !pad.down[PAD_VIEW], "gamepad menu or view pressed");
    }
    // The profile is latched when the source goes away, so the event comes only when a path gets a kind
    // of source other than its last.
    bool change = false;
    for (int p = 0; p < 3; ++p) {
        const int is = reported(mode, p);
        change |= is && is != latched[p];
        if (is) latched[p] = is;
    }
    if (previous >= 0) {
        if (change) CHECK(profileEvents > before, "profile change event %d -> %d", previous, mode);
        else CHECK(profileEvents == before, "no profile event %d -> %d", previous, mode);
    }
}

static void step(int mode, int previous) {
    write(mode);
    usleep(70000);  // One 50 ms poll.
    expect(mode, previous);
}

// Looks again and again for some time, more than one poll, and wants every look to show the mode: the
// sources, the joints and the head's tracked bit. One look elsewhere is a flicker.
static void holds(int mode, int ms, const char *why) {
    timespec start, t;
    clock_gettime(CLOCK_MONOTONIC, &start);
    int looks = 0, other = 0;
    do {
        syncActions();
        const Seen s = observe();
        bool as = !!(s.viewInFloor.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) == !!(mode & 1);
        for (int h = 0; h < 2; ++h) {
            const int kind = kindOf(mode, h);
            as &= s.selectActive[h] == (kind != 0) && s.squeeze[h] == (kind == 2) && s.grasp[h] == (kind == 4) &&
                  s.jointsActive[h] == !!(mode & 4);
        }
        ++looks;
        other += !as;
        usleep(10000);
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - start.tv_sec) * 1000 + (t.tv_nsec - start.tv_nsec) / 1000000 < ms);
    printf("mode %2d held over %d looks in %d ms, %d elsewhere: %s\n", mode, looks, ms, other, why);
    CHECK(other == 0 && looks > 3, "%s: %d of %d looks did not show mode %d", why, other, looks, mode);
}

// A press seen down and up, and how far a value went.
struct Range {
    int down = 0, up = 0, touched = 0, bare = 0, between = 0;
    float low = 1, high = 0;
    void add(const Pressed &p) {
        ++(p.pressed ? down : up);
        touched += p.touched;
        bare += p.touched && !p.pressed;
        between += p.value > 0 && p.value < 1;
        low = std::fmin(low, p.value);
        high = std::fmax(high, p.value);
    }
    bool both() const { return down > 0 && up > 0; }
};
// Which quarters of the plane a thumbstick was seen in, and how far out.
struct Circle {
    int quarters = 0;
    float least = 9, most = 0;
    void add(const XrVector2f &v) {
        const float r = std::hypot(v.x, v.y);
        least = std::fmin(least, r);
        most = std::fmax(most, r);
        quarters |= 1 << ((v.x > 0) + 2 * (v.y > 0));
    }
};

// A Sense pair over the trainer's window for it, 12 s by default: every control of the script must be
// seen through its whole press in any window of that length, whatever the moment it opens, since the
// script is periodic in absolute time and has no start. The buttons are named as the client's profile
// has them: under Chromium's suggestions the Touch names for square and triangle, cross and circle.
static void senseWindow(int mode, int ms) {
    write(mode);
    usleep(70000);
    Range trigger[2], squeeze[2], upper[2], lower[2];
    Circle stick[2];
    XrVector3f first[2]{};
    float moved[2] = {}, fastest[2] = {}, worst[2] = {};
    int looks = 0, menus = 0, lost = 0, together = 0, untouched = 0, flagless = 0;
    timespec start, t;
    clock_gettime(CLOCK_MONOTONIC, &start);
    do {
        syncActions();
        const Seen s = observe();
        for (int h = 0; h < 2; ++h) {
            trigger[h].add(s.trigger[h]);
            squeeze[h].add(s.squeezed[h]);
            upper[h].add(s.upper[h]);
            lower[h].add(s.lower[h]);
            stick[h].add(s.axis[h]);
            menus += s.menu[h];
            lost += !s.selectActive[h];
            together += s.upper[h].pressed && s.lower[h].pressed;
            untouched += !s.stickButton[h].touched;
            const Located &g = s.gripInLocal[h];
            if (!looks) first[h] = g.at.pose.position;
            moved[h] = std::fmax(moved[h], apart(g.at.pose.position, first[h]));
            flagless += g.speed.velocityFlags != XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
            const XrVector3f &w = g.speed.angularVelocity;
            fastest[h] = std::fmax(fastest[h], std::hypot(w.x, w.y, w.z));
            worst[h] = std::fmax(worst[h], spinError(grip[h], s.at, g));
        }
        ++looks;
        usleep(30000);
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - start.tv_sec) * 1000 + (t.tv_nsec - start.tv_nsec) / 1000000 < ms);
    for (int h = 0; h < 2; ++h) {
        printf("mode %d, %s Sense over %d looks in %d ms: trigger %.2f..%.2f pressed %d touched %d, squeeze %.2f..%.2f "
               "pressed %d and between 0 and 1 in %d, thumbstick at %.2f..%.2f in %d quarters, upper button pressed "
               "%d touched alone %d, lower button pressed %d touched alone %d, grip moved %.3f m, angular velocity up "
               "to %.2f rad/s and at most %.4f rad/s from the turn of the pose\n",
               mode, handName[h], looks, ms, trigger[h].low, trigger[h].high, trigger[h].down, trigger[h].touched,
               squeeze[h].low, squeeze[h].high, squeeze[h].down, squeeze[h].between, stick[h].least, stick[h].most,
               __builtin_popcount(stick[h].quarters), upper[h].down, upper[h].bare, lower[h].down, lower[h].bare,
               moved[h], fastest[h], worst[h]);
        CHECK(trigger[h].low < .05f && trigger[h].high > .95f && trigger[h].both(), "%s trigger", handName[h]);
        CHECK(trigger[h].touched >= trigger[h].down, "%s trigger touched while pressed", handName[h]);
        // A Sense has a squeeze click and no squeeze value, so a value bound to it is 0 or 1 and nothing
        // between, also where Monado binds a Touch's squeeze value to that click.
        CHECK(squeeze[h].low == 0 && squeeze[h].high == 1 && !squeeze[h].between && squeeze[h].both(), "%s squeeze",
              handName[h]);
        CHECK(trigger[h].between > 0, "%s trigger has no value between 0 and 1", handName[h]);
        CHECK(stick[h].quarters == 15 && stick[h].least > .98f && stick[h].most < 1.02f, "%s thumbstick circle",
              handName[h]);
        CHECK(upper[h].both() && upper[h].bare > 0 && lower[h].both() && lower[h].bare > 0, "%s face buttons",
              handName[h]);
        // The trainer's check for a Sense wants the grip to move more than 0.02 m in its window.
        CHECK(moved[h] > .02f, "%s grip moved %f m", handName[h], moved[h]);
        // The roll's rate peaks at 0.5 rad times 2 pi times 0.2 Hz, 0.63 rad/s, twice in each 5 s.
        CHECK(fastest[h] > .6f && fastest[h] < .65f && worst[h] < .01f, "%s angular velocity", handName[h]);
    }
    CHECK(!menus && !lost && !together && !untouched && !flagless && looks > 100,
          "Sense window: %d menu presses, %d looks without a source, %d with both face buttons down, %d with the "
          "thumbstick untouched, %d with other velocity flags than angular, %d looks",
          menus, lost, together, untouched, flagless, looks);
}

// Two callers that ask for the same time must get the same pose, since the compositor asks for the
// times the application asked for. A second thread and this one locate both grips, with velocity, and
// the viewer's position for the same eight times, from 50 ms back to 90 ms ahead, at different moments
// and at once. The viewer's orientation is the head's own prediction and is not compared.
// In process the two threads call the driver themselves, so a pose that depends on the calling thread
// or on the moment of the call fails here. Over the IPC it is the moment of the call alone: every call
// of a client waits for its reply under the connection's one mutex (Monado at the pin,
// src/xrt/ipc/shared/proto.py:71-73) and the service answers a client on one thread
// (src/xrt/ipc/server/ipc_server_process.c:1106), so both threads reach the driver on that one.
struct Asked {
    Located grip[2];
    XrVector3f head;
};
static Asked ask(XrTime t) {
    Asked a{};
    for (int h = 0; h < 2; ++h) a.grip[h] = locate(grip[h], local, t);
    XrSpaceLocation v{XR_TYPE_SPACE_LOCATION};
    XR(CALL(xrLocateSpace)(view, local, t, &v));
    a.head = v.pose.position;
    return a;
}
static void sameTime(int mode) {
    write(mode);
    usleep(70000);
    for (int i = 0; i < 3; ++i) syncActions();
    enum { TIMES = 8 };
    XrTime times[TIMES];
    const XrTime t = now();
    for (int i = 0; i < TIMES; ++i) times[i] = t - 50000000 + i * 20000000;
    Asked first[TIMES], second[TIMES], third[TIMES];
    for (int i = 0; i < TIMES; ++i) first[i] = ask(times[i]);
    usleep(30000);
    std::thread other([&] {
        for (int i = TIMES - 1; i >= 0; --i) second[i] = ask(times[i]);
    });
    for (int i = 0; i < TIMES; ++i) third[i] = ask(times[i]);
    other.join();
    double worst = 0;
    int located = 0, flags = 0;
    for (int i = 0; i < TIMES; ++i) {
        for (const Asked *o : {&second[i], &third[i]}) {
            const Asked &a = first[i];
            worst = std::fmax(worst, apart(a.head, o->head));
            for (int h = 0; h < 2; ++h) {
                const Located &x = a.grip[h], &y = o->grip[h];
                flags += x.at.locationFlags != y.at.locationFlags || x.speed.velocityFlags != y.speed.velocityFlags;
                located += !!(x.at.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
                const XrQuaternionf &q = x.at.pose.orientation, &r = y.at.pose.orientation;
                worst = std::fmax(worst, apart(x.at.pose.position, y.at.pose.position));
                worst = std::fmax(worst, std::fabs(q.x - r.x) + std::fabs(q.y - r.y) + std::fabs(q.z - r.z) +
                                             std::fabs(q.w - r.w));
                worst = std::fmax(worst, apart(x.speed.angularVelocity, y.speed.angularVelocity));
            }
        }
    }
    // The poses must differ from one time to the next, or the comparison shows nothing.
    const float path = apart(first[0].grip[1].at.pose.position, first[TIMES - 1].grip[1].at.pose.position);
    printf("mode %d: two callers, %d times each, %d grip poses compared: largest difference %g, %d with other flags; "
           "the right grip moves %.4f m over those times\n",
           mode, TIMES, located, worst, flags, path);
    CHECK(worst < 1e-6 && !flags && located == 4 * TIMES && path > 1e-4f, "same time, another pose in mode %d", mode);
}

// The patched client's gamepad over one round of its script and a little more: every button down and
// up, no two of a group together, the triggers to full scale, both sticks round at full deflection.
static void padWindow(int mode, int ms) {
    write(mode);
    usleep(70000);
    int down[PAD_BUTTONS] = {}, up[PAD_BUTTONS] = {}, looks = 0, inactive = 0, pairs = 0;
    float high[2] = {};
    Circle stick[2];
    timespec start, t;
    clock_gettime(CLOCK_MONOTONIC, &start);
    do {
        syncActions();
        const Pad p = readPad();
        inactive += p.active != PAD_ACTIONS;
        for (int b = 0; b < PAD_BUTTONS; ++b) ++(p.down[b] ? down : up)[b];
        pairs += p.down[PAD_A] + p.down[PAD_B] + p.down[PAD_X] + p.down[PAD_Y] > 1;
        pairs += p.down[PAD_UP] + p.down[PAD_RIGHT] + p.down[PAD_DOWN] + p.down[PAD_LEFT] > 1;
        for (int i = 0; i < 2; ++i) {
            high[i] = std::fmax(high[i], p.trigger[i]);
            stick[i].add(p.stick[i]);
        }
        ++looks;
        usleep(30000);
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - start.tv_sec) * 1000 + (t.tv_nsec - start.tv_nsec) / 1000000 < ms);
    int pressed = 0;
    for (int b = 0; b < PAD_MENU; ++b) pressed += down[b] > 0 && up[b] > 0;
    printf("mode %d, gamepad over %d looks in %d ms: %d of 12 buttons seen down and up, menu down %d, view down %d, "
           "triggers to %.2f and %.2f, sticks at %.2f..%.2f and %.2f..%.2f in %d and %d quarters\n",
           mode, looks, ms, pressed, down[PAD_MENU], down[PAD_VIEW], high[0], high[1], stick[0].least, stick[0].most,
           stick[1].least, stick[1].most, __builtin_popcount(stick[0].quarters), __builtin_popcount(stick[1].quarters));
    CHECK(pressed == 12 && !down[PAD_MENU] && !down[PAD_VIEW] && !pairs && !inactive,
          "gamepad buttons: %d pairs, %d inactive", pairs, inactive);
    CHECK(high[0] > .95f && high[1] > .95f, "gamepad triggers");
    for (int i = 0; i < 2; ++i)
        CHECK(stick[i].quarters == 15 && stick[i].least > .98f && stick[i].most < 1.02f, "gamepad %s stick",
              padSide[i]);
}

// One vibration on each output the patched client has. The runtime's log, which run.sh reads, shows
// where each arrived.
static void buzz(int mode) {
    XrHapticVibration v{XR_TYPE_HAPTIC_VIBRATION, nullptr, 50000000, XR_FREQUENCY_UNSPECIFIED, .5f};
    int results[6];
    for (int i = 0; i < 6; ++i) {
        XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO, nullptr, i < 2 ? handHaptic[i] : padHaptic[i - 2],
                                XR_NULL_PATH};
        results[i] = CALL(xrApplyHapticFeedback)(session, &info, reinterpret_cast<XrHapticBaseHeader *>(&v));
        CHECK(results[i] == XR_SUCCESS, "haptic output %d in mode %d: %d", i, mode, results[i]);
    }
    printf("mode %d: vibration on the left and right hand %d/%d, on the gamepad's four outputs %d/%d/%d/%d\n", mode,
           results[0], results[1], results[2], results[3], results[4], results[5]);
}

// The gamepad's orientation, which the Xbox profile has no path for, through XR_MNDX_xdev_space: it
// must be an orientation alone with an angular velocity that is the turn of that orientation. The space
// names the device, not the role, so it is there in every mode. LOCAL is made at the head's heading of
// that moment, so the roll is measured as the turn from the first look, about whatever level axis it has.
static void padOrientation() {
    float least = 0, most = 0, worst = 0, astray = 0;
    XrSpaceLocationFlags flags = 0;
    XrSpaceVelocityFlags speed = 0;
    XrQuaternionf first{};
    XrVector3f axis{};
    bool found = false;
    for (int i = 0; i < 180; ++i) {  // The roll takes 5 s.
        const XrTime t = now();
        const Located l = locate(padSpace, local, t);
        flags = l.at.locationFlags;
        speed = l.speed.velocityFlags;
        if (!i) first = l.at.pose.orientation;
        // Over one second this is the turn itself: its axis times its angle.
        const XrVector3f turn = spin(first, l.at.pose.orientation, 1);
        const float angle = std::hypot(turn.x, turn.y, turn.z);
        if (!found && angle > .05f) {
            axis = {turn.x / angle, turn.y / angle, turn.z / angle};
            found = true;
        }
        const float along = turn.x * axis.x + turn.y * axis.y + turn.z * axis.z;
        if (found) astray = std::fmax(astray, apart(turn, {along * axis.x, along * axis.y, along * axis.z}));
        least = std::fmin(least, along);
        most = std::fmax(most, along);
        worst = std::fmax(worst, spinError(padSpace, t, l));
        usleep(30000);
    }
    printf("gamepad through XR_MNDX_xdev_space: location flags %llx, velocity flags %llx, turns through %.2f rad "
           "about the axis (%.2f %.2f %.2f) and at most %.4f rad off it, angular velocity at most %.4f rad/s from "
           "the turn of the pose\n",
           (unsigned long long)flags, (unsigned long long)speed, most - least, axis.x, axis.y, axis.z, astray, worst);
    // Monado gives a device without a position a valid one at its tracking origin. It is not tracked.
    CHECK(flags == (XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
                    XR_SPACE_LOCATION_POSITION_VALID_BIT),
          "gamepad location flags %llx", (unsigned long long)flags);
    CHECK(speed == XR_SPACE_VELOCITY_ANGULAR_VALID_BIT, "gamepad velocity flags %llx", (unsigned long long)speed);
    // From -0.5 to 0.5 rad, about its own z axis, which is level whatever the heading.
    CHECK(found && most - least > .98f && most - least < 1.01f && astray < 1e-3f && std::fabs(axis.y) < 1e-3f &&
              worst < .01f,
          "gamepad roll");
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const bool edges = !strcmp(argv[2], "edges"), late = !strcmp(argv[2], "late");
    patched = !strcmp(argv[2], "patched");
    const bool on = edges || late || patched || !strcmp(argv[2], "on");
    if (argc < (edges || late ? 5 : on ? 4 : 3)) return 2;
    if (on) steer = argv[3];
    void *lib = dlopen(argv[1], RTLD_NOW);
    if (!lib) {
        printf("FATAL %s\n", dlerror());
        return 2;
    }
    auto negotiate = reinterpret_cast<XrResult (*)(const XrNegotiateLoaderInfo *, XrNegotiateRuntimeRequest *)>(
        dlsym(lib, "xrNegotiateLoaderRuntimeInterface"));
    XrNegotiateLoaderInfo loader{XR_LOADER_INTERFACE_STRUCT_LOADER_INFO,
                                 XR_LOADER_INFO_STRUCT_VERSION,
                                 sizeof(XrNegotiateLoaderInfo),
                                 1,
                                 XR_CURRENT_LOADER_RUNTIME_VERSION,
                                 XR_MAKE_VERSION(1, 0, 0),
                                 XR_CURRENT_API_VERSION};
    XrNegotiateRuntimeRequest runtime{XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST, XR_RUNTIME_INFO_STRUCT_VERSION,
                                      sizeof(XrNegotiateRuntimeRequest)};
    XR(negotiate(&loader, &runtime));
    gipa = runtime.getInstanceProcAddr;

    // The runtime must list these for Chromium to enable hand input (openxr_hand_tracker.cc).
    uint32_t count = 0;
    XR(CALL(xrEnumerateInstanceExtensionProperties)(nullptr, 0, &count, nullptr));
    std::vector<XrExtensionProperties> listed(count, {XR_TYPE_EXTENSION_PROPERTIES});
    XR(CALL(xrEnumerateInstanceExtensionProperties)(nullptr, count, &count, listed.data()));
    const auto lists = [&](const char *w) {
        bool found = false;
        for (auto &e : listed) found |= !strcmp(e.extensionName, w);
        return found;
    };
    std::vector<const char *> wanted = {"XR_MND_headless", "XR_KHR_convert_timespec_time", "XR_EXT_hand_tracking",
                                        "XR_EXT_hand_interaction", "XR_EXT_local_floor"};
    for (const char *w : wanted) CHECK(lists(w), "runtime lists %s", w);
    // Chromium enables the extension of each of its profiles that the runtime lists, and suggests that
    // profile then (openxr_platform_helper.cc:190-205, openxr_controller.cc:279-285). Most of their
    // devices are not the scripted ones, so a Touch must still come out as oculus/touch_controller.
    std::vector<Profile> profiles;
    for (const Profile &p : chromium) {
        if (!*p.extension || lists(p.extension)) {
            profiles.push_back(p);
            if (*p.extension && strcmp(p.extension, "XR_EXT_hand_interaction")) wanted.push_back(p.extension);
        } else {
            printf("not suggested: %s, since the runtime does not list %s\n", p.path, p.extension);
        }
    }
    printf("%zu of Chromium's 12 profiles are suggested\n", profiles.size());
    // The Sense's own profile is in a Monado extension that Chromium does not know.
    printf("runtime lists XR_MNDX_psvr2_interaction=%d XR_KHR_generic_controller=%d XR_MNDX_xdev_space=%d\n",
           lists("XR_MNDX_psvr2_interaction"), lists("XR_KHR_generic_controller"), lists("XR_MNDX_xdev_space"));
    if (patched) {
        for (const char *w : {senseProfile.extension, XR_MNDX_XDEV_SPACE_EXTENSION_NAME}) {
            CHECK(lists(w), "runtime lists %s", w);
            wanted.push_back(w);
        }
        profiles.push_back(senseProfile);
    }
    XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(create.applicationInfo.applicationName, "sim_check");
    create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34);
    create.enabledExtensionCount = uint32_t(wanted.size());
    create.enabledExtensionNames = wanted.data();
    XR(CALL(xrCreateInstance)(&create, &instance));

    XrSystemGetInfo get{XR_TYPE_SYSTEM_GET_INFO, nullptr, XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    XrSystemId system;
    XR(CALL(xrGetSystem)(instance, &get, &system));
    XrSystemHandTrackingPropertiesEXT handProps{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES, &handProps};
    XR(CALL(xrGetSystemProperties)(instance, system, &props));
    printf("system position=%d hands=%d\n", props.trackingProperties.positionTracking, handProps.supportsHandTracking);
    CHECK(!!props.trackingProperties.positionTracking == on, "system position tracking");
    CHECK(!!handProps.supportsHandTracking == on, "system hand tracking");

    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO, nullptr, 0, system};
    XR(CALL(xrCreateSession)(instance, &sci, &session));
    for (int i = 0; i < 100 && state != XR_SESSION_STATE_READY; ++i) {
        poll();
        usleep(10000);
    }
    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO, nullptr, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
    XR(CALL(xrBeginSession)(session, &begin));

    hands[0] = path("/user/hand/left");
    hands[1] = path("/user/hand/right");
    gamepad = path("/user/gamepad");
    const auto make = [](XrActionSet set, const std::string &name, XrActionType type) {
        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        snprintf(info.actionName, sizeof(info.actionName), "%s", name.c_str());
        strcpy(info.localizedActionName, info.actionName);
        info.actionType = type;  // No subaction paths: the set is the hand.
        XrAction a;
        XR(CALL(xrCreateAction)(set, &info, &a));
        return a;
    };
    for (int h = 0; h < 2; ++h) {
        const std::string prefix = std::string(handName[h]) + "_controller_";
        XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
        snprintf(asci.actionSetName, sizeof(asci.actionSetName), "%s_action_set", handName[h]);
        strcpy(asci.localizedActionSetName, asci.actionSetName);
        XR(CALL(xrCreateActionSet)(instance, &asci, &actionSet[h]));
        for (int b = 0; b < BUTTONS; ++b) {
            for (int k = 0; k < KINDS; ++k) {
                button[h][b][k] = make(actionSet[h], prefix + buttonName[b] + "_button_" + kindName[k],
                                       k == VALUE ? XR_ACTION_TYPE_FLOAT_INPUT : XR_ACTION_TYPE_BOOLEAN_INPUT);
            }
        }
        trackpadAction[h] = make(actionSet[h], prefix + "trackpad_axis", XR_ACTION_TYPE_VECTOR2F_INPUT);
        stickAction[h] = make(actionSet[h], prefix + "thumbstick_axis", XR_ACTION_TYPE_VECTOR2F_INPUT);
        gripAction[h] = make(actionSet[h], prefix + "grip_pose", XR_ACTION_TYPE_POSE_INPUT);
        aimAction[h] = make(actionSet[h], prefix + "aim_pose", XR_ACTION_TYPE_POSE_INPUT);
        if (patched) handHaptic[h] = make(actionSet[h], prefix + "haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT);
    }
    for (const Profile &p : profiles) suggest(p);
    if (patched) {
        // A third set, made as the two hands' are, for the one profile OpenXR has on /user/gamepad.
        XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy(asci.actionSetName, "gamepad_action_set");
        strcpy(asci.localizedActionSetName, asci.actionSetName);
        XR(CALL(xrCreateActionSet)(instance, &asci, &padSet));
        std::vector<XrActionSuggestedBinding> b;
        const std::string top = "/user/gamepad";
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            padButton[i] = make(padSet, std::string("gamepad_") + padButtonName[i], XR_ACTION_TYPE_BOOLEAN_INPUT);
            b.push_back({padButton[i], path((top + "/input/" + padButtonName[i] + "/click").c_str())});
        }
        for (int i = 0; i < 2; ++i) {
            padTrigger[i] = make(padSet, std::string("gamepad_trigger_") + padSide[i], XR_ACTION_TYPE_FLOAT_INPUT);
            b.push_back({padTrigger[i], path((top + "/input/trigger_" + padSide[i] + "/value").c_str())});
            padStick[i] = make(padSet, std::string("gamepad_stick_") + padSide[i], XR_ACTION_TYPE_VECTOR2F_INPUT);
            b.push_back({padStick[i], path((top + "/input/thumbstick_" + padSide[i]).c_str())});
        }
        for (int i = 0; i < 4; ++i) {
            padHaptic[i] = make(padSet, std::string("gamepad_") + padHapticName[i], XR_ACTION_TYPE_VIBRATION_OUTPUT);
            b.push_back({padHaptic[i], path((top + "/output/" + padHapticName[i]).c_str())});
        }
        XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, path(xbox),
                                               uint32_t(b.size()), b.data()};
        XrResult r = CALL(xrSuggestInteractionProfileBindings)(instance, &s);
        printf("suggest %s: %zu bindings, result %d\n", xbox, b.size(), r);
        XR(r);
    }
    XrActionSet sets[3] = {actionSet[0], actionSet[1], padSet};
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO, nullptr, patched ? 3u : 2u, sets};
    XR(CALL(xrAttachSessionActionSets)(session, &attach));

    local = reference(XR_REFERENCE_SPACE_TYPE_LOCAL);
    floorSpace = reference(XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT);
    view = reference(XR_REFERENCE_SPACE_TYPE_VIEW);
    for (int h = 0; h < 2; ++h) {
        XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO, nullptr, gripAction[h], XR_NULL_PATH,
                                     {{0, 0, 0, 1}, {0, 0, 0}}};
        XR(CALL(xrCreateActionSpace)(session, &info, &grip[h]));
        info.action = aimAction[h];
        XR(CALL(xrCreateActionSpace)(session, &info, &aim[h]));
        XrHandTrackerCreateInfoEXT ht{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT, nullptr,
                                      h ? XR_HAND_RIGHT_EXT : XR_HAND_LEFT_EXT, XR_HAND_JOINT_SET_DEFAULT_EXT};
        XrResult r = CALL(xrCreateHandTrackerEXT)(session, &ht, &tracker[h]);
        CHECK(XR_SUCCEEDED(r) == on, "hand tracker %d result %d", h, r);
    }
    for (int i = 0; i < 100 && state != XR_SESSION_STATE_FOCUSED; ++i) {
        poll();
        usleep(10000);
    }
    CHECK(state == XR_SESSION_STATE_FOCUSED, "session state %d", state);

    if (!on) {
        // Without a mode file and a property the driver is as before: no sources, head at the tracking origin. That
        // origin is the floor, and Monado puts LOCAL 1.6 m above it, so the viewer is 1.6 m under LOCAL.
        usleep(70000);
        syncActions();
        Seen s = observe();
        printf("off: profile=%s select=%d view y=%.2f local y=%.2f flags=%llx\n", s.profile[0].c_str(),
               s.selectActive[0], s.viewInFloor.pose.position.y, s.viewInLocal.pose.position.y,
               (unsigned long long)s.viewInFloor.locationFlags);
        CHECK(!s.selectActive[0] && !s.selectActive[1], "no input source");
        CHECK(std::fabs(s.viewInFloor.pose.position.y) < 1e-3f, "unpatched head height %f",
              s.viewInFloor.pose.position.y);
        CHECK(std::fabs(s.viewInLocal.pose.position.y + 1.6f) < 1e-3f, "unpatched viewer in LOCAL %f",
              s.viewInLocal.pose.position.y);
        CHECK(!(s.viewInFloor.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT), "position not tracked");
    } else if (edges) {
        // The runtime started with the file at 2 and the property at 4: both valid, and different. The
        // file gives the mode, and the property is not read again, whatever either of them does.
        const std::string file = argv[3], property = argv[4];
        // A controller turns with the yaw of the newest head call, which is 0 before the first one. In a
        // walk the first mode has no source. Here it has two, so the head is asked for once beforehand.
        syncActions();
        observe();
        expect(2, -1);  // The file wins.
        store(property, 5);
        holds(2, 200, "the property changes while the file gives the mode");
        store(file, 7);
        usleep(70000);
        expect(7, 2);
        store(property, 0);  // As the which-source check of SIM.md leaves the property.
        cut(file);
        holds(7, 250, "the file is empty in the middle of a rewrite in place, the property valid at 0");
        fill(file, 5);
        usleep(70000);
        expect(5, 7);
        drop(file);
        holds(5, 250, "the file is removed, the property valid at 0");
        store(property, 6);
        holds(5, 150, "the property changes after the file is removed");
        store(file, 3);  // The file steers again as soon as it is valid.
        usleep(70000);
        expect(3, 5);
    } else if (late) {
        // The runtime started with the property at 4 and no file. The property gives the mode, and a
        // file written later is not read, whatever either of them does.
        const std::string file = argv[3], property = argv[4];
        syncActions();
        observe();
        expect(4, -1);
        store(file, 3);
        holds(4, 200, "a file is written after a start on the property");
        drop(property);
        holds(4, 250, "the property is cleared, a file valid at 3");
        store(property, 5);
        usleep(70000);
        expect(5, 4);
    } else if (patched) {
        // What the runtime gives a client that asks for the Sense's own profile and for the gamepad.
        // The gamepad comes and goes, then a Sense pair beside it, a Sense for a Touch and back, each of
        // which now changes the profile, and the trainer's three states for a controller that is taken
        // away and put back: 19, 1, 19.
        XrXDevListMNDX list;
        XrCreateXDevListInfoMNDX xli{XR_TYPE_CREATE_XDEV_LIST_INFO_MNDX};
        XR(CALL(xrCreateXDevListMNDX)(session, &xli, &list));
        XrXDevIdMNDX ids[32];
        uint32_t devices = 0;
        XR(CALL(xrEnumerateXDevsMNDX)(list, 32, &devices, ids));
        for (uint32_t i = 0; i < devices; ++i) {
            XrGetXDevInfoMNDX gi{XR_TYPE_GET_XDEV_INFO_MNDX, nullptr, ids[i]};
            XrXDevPropertiesMNDX p{XR_TYPE_XDEV_PROPERTIES_MNDX};
            XR(CALL(xrGetXDevPropertiesMNDX)(list, &gi, &p));
            printf("device %u: name=\"%s\" serial=\"%s\" canCreateSpace=%d\n", i, p.name, p.serial, p.canCreateSpace);
            if (!strcmp(p.name, "Scripted Xbox gamepad") && p.canCreateSpace) {
                XrCreateXDevSpaceInfoMNDX si{XR_TYPE_CREATE_XDEV_SPACE_INFO_MNDX, nullptr, list, ids[i],
                                             {{0, 0, 0, 1}, {0, 0, 0}}};
                XR(CALL(xrCreateXDevSpaceMNDX)(session, &si, &padSpace));
            }
        }
        // The head and the seven scripted devices.
        CHECK(devices == 8 && padSpace != XR_NULL_HANDLE, "%u devices, gamepad space %d", devices,
              padSpace != XR_NULL_HANDLE);
        const int order[] = {0, 128, 0, 128, 146, 18, 2, 18, 130, 19, 1, 19, 26, 22, 150, 0};
        int previous = -1;
        for (int mode : order) {
            step(mode, previous);
            // Outputs are tried where each kind of device holds its role, and where nothing holds the
            // gamepad's: an output with nothing behind it must still succeed.
            if (mode == 146 || mode == 130 || mode == 22) buzz(mode);
            previous = mode;
        }
        padWindow(128, 8500);
        if (padSpace != XR_NULL_HANDLE) padOrientation();
        senseWindow(19, 12000);
        sameTime(147);
    } else {
        // Every state, then every transition between kinds of source, in one session. 8 and 9 are
        // 0 and 1: the single-controller bit means nothing without the controller bit.
        // Then the values with a PS VR2 Sense or the gamepad. 16 and 20 are 0 and 4: the bit that
        // names the controllers means nothing without the controller bit. 18, 2, 18 swaps the Sense
        // for the Touch and back, which this client cannot tell by the profile. 19, 1, 19 is the
        // trainer's Sense pair taken away and put back. 34 and 50 have a kind kept for later, which
        // gives a Touch; 274 is 18 with a bit that means nothing yet; 1023 is every bit.
        const int order[] = {0,  1,  2,  3,   4,   5,   6,  7,  8,  9,  10, 11, 12, 13,  14, 15, 4,   2,   0,  4,  0,
                             2,  6,  2,  7,   0,   10,  2,  10, 14, 4,  14, 6,  15, 0,   14, 0,  16,  18,  19, 22, 26,
                             128, 146, 130, 2, 18, 2,  19, 1,  19, 3,  19, 27, 30, 22,  6,  4,  20,  148, 34, 50, 18,
                             274, 1023, 0};
        int previous = -1;
        for (int mode : order) {
            step(mode, previous);
            previous = mode;
        }
        // Select must pulse to full scale for each kind of source, and the 6DoF head must move.
        for (int mode : {3, 5}) {
            write(mode);
            usleep(70000);
            float low = 1, high = 0, moved = 0, least = 9, most = 0;
            XrVector3f first{};
            int pressed = 0, released = 0, lower = 0, turning = 0;
            for (int i = 0; i < 110; ++i) {
                syncActions();
                Seen s = observe();
                low = std::fmin(low, s.select[0]);
                high = std::fmax(high, s.select[0]);
                ++(s.selectPressed[0] ? pressed : released);
                const XrVector3f &p = s.viewInFloor.pose.position;
                if (!i) first = p;
                moved = std::fmax(moved, std::hypot(p.x - first.x, p.z - first.z));
                for (int h = 0; h < 2; ++h) {
                    const float deflection = std::hypot(s.axis[h].x, s.axis[h].y);
                    least = std::fmin(least, deflection);
                    most = std::fmax(most, deflection);
                    lower += s.lower[h].pressed || s.lower[h].touched;
                    turning += s.gripInLocal[h].speed.velocityFlags != 0;
                }
                usleep(40000);
            }
            printf("mode %d: select range %.2f..%.2f pressed %d of %d looks, head up to %.3f m from its first place\n",
                   mode, low, high, pressed, pressed + released, moved);
            CHECK(low < .05f && high > .95f, "select pulses");
            // The boolean press on a float path is what gives Chromium selectstart and selectend.
            CHECK(pressed > 0 && released > 0, "press action follows the pulse");
            // The distance on the floor, whatever the heading the reference space was made at. The range of
            // one axis of that space can stay near .05 m for seconds: it mixes the script's x and z, which
            // have near frequencies. The z path alone spans .18 m in these 4.4 s, so some look is .09 m away.
            CHECK(moved > .05f, "head moves");
            // The Touch's script is the one it had before there was a Sense: a thumbstick circle at 0.3,
            // the y and b buttons never pressed or touched, no velocity on the grip.
            if (mode == 3) {
                printf("mode 3: Touch thumbsticks at %.2f..%.2f, y or b down or touched in %d looks, a velocity in "
                       "%d\n",
                       least, most, lower, turning);
                CHECK(least > .28f && most < .32f && !lower && !turning, "the Touch script changed");
            }
        }
        senseWindow(19, 12000);
        for (int mode : {3, 5, 18, 19, 22}) sameTime(mode);
    }
    if (on) printf("wrote %d modes, %d of them a change\n", written, changes);

    for (int h = 0; h < 2; ++h) {
        if (tracker[h]) XR(CALL(xrDestroyHandTrackerEXT)(tracker[h]));
    }
    XR(CALL(xrDestroySession)(session));
    XR(CALL(xrDestroyInstance)(instance));
    printf("%s mode=%s failures=%d\n", failures ? "FAILED" : "PASSED", argv[2], failures);
    return failures ? 1 : 0;
}
