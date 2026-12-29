// SPDX-License-Identifier: MIT
// OpenXR client check for the scripted devices. Its input has the shape of
// Chromium's OpenXR back end at the browser's pin (read:
// device/vr/openxr/openxr_controller.cc:195-252, 273-324, 413-460, 646-715 and
// openxr_input_helper.cc:144, 195-207): one action set per hand, actions made
// without subaction paths, a boolean press, a float value and a boolean touch
// action per button, bindings suggested once per profile for both hands, both
// sets synchronised with a null subaction path, and an input source only
// while the trigger button has an active action. Of Chromium's twelve
// profiles it suggests the five these devices can meet: the simple
// controller, Touch, Touch Plus and Touch Pro where the runtime lists their
// extensions, and EXT hand interaction. Chromium's trackpad and shoulder
// actions, which none of the five binds, are not made. Loads the runtime
// library directly.
//
//   sim_check LIBRARY off                  the driver must be as in an ordinary build
//   sim_check LIBRARY on STEER             every mode and change, written to STEER
//   sim_check LIBRARY edges FILE PROPERTY  a start on the file: the property is never read after it
//   sim_check LIBRARY late FILE PROPERTY   a start on the property: a file written later is never read
//
// STEER, FILE and PROPERTY are the paths the runtime was given for its mode
// file (PACIFIC_SIM_FILE) and its property stand-in (PACIFIC_SIM_PROPERTY).
#define XR_USE_TIMESPEC 1
#include <time.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <string>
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

enum Button { TRIGGER, SQUEEZE, THUMBSTICK, THUMBREST, UPPER, LOWER, GRASP, MENU, BUTTONS };
enum Kind { PRESS, VALUE, TOUCH, KINDS };
static const char *const buttonName[BUTTONS] = {"trigger", "squeeze",      "thumbstick", "thumbrest",
                                                "upper_button", "lower_button", "grasp",      "menu"};
static const char *const kindName[KINDS] = {"press", "value", "touch"};
static const char *const handName[2] = {"left", "right"};

static XrSession session;
static XrPath hands[2];
static XrActionSet actionSet[2];
static XrAction button[2][BUTTONS][KINDS], stickAction[2], gripAction[2], aimAction[2];
static XrSpace local, floorSpace, view, grip[2], aim[2];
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
    XrActiveActionSet active[2] = {{actionSet[0], XR_NULL_PATH}, {actionSet[1], XR_NULL_PATH}};
    XrActionsSyncInfo info{XR_TYPE_ACTIONS_SYNC_INFO, nullptr, 2, active};
    XrResult r = CALL(xrSyncActions)(session, &info);
    poll();
    return r;
}

// The component paths Chromium binds, by profile (read: openxr_interaction_profiles.cc:160-222, 294-323,
// 523-541). hand is 0 or 1 for a binding only that hand's set gets, -1 for both. A button's press action
// is boolean even where its path is a float, as the trigger's is.
struct Bind {
    int hand;
    Button b;
    Kind k;
    const char *path;
};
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
static const std::vector<Bind> bareBinds = {{-1, TRIGGER, PRESS, "/input/pinch_ext/value"},
                                            {-1, TRIGGER, VALUE, "/input/pinch_ext/value"},
                                            {-1, GRASP, PRESS, "/input/grasp_ext/value"},
                                            {-1, GRASP, VALUE, "/input/grasp_ext/value"}};

// One call per profile with the bindings of both hands, as Chromium collects them. A refusal is fatal
// here because it is fatal to Chromium's input.
static void suggest(const char *profile, const std::vector<Bind> &binds, bool stick) {
    std::vector<XrActionSuggestedBinding> b;
    for (int h = 0; h < 2; ++h) {
        const std::string top = std::string("/user/hand/") + handName[h];
        b.push_back({gripAction[h], path((top + "/input/grip/pose").c_str())});
        b.push_back({aimAction[h], path((top + "/input/aim/pose").c_str())});
        for (const Bind &m : binds) {
            if (m.hand < 0 || m.hand == h) b.push_back({button[h][m.b][m.k], path((top + m.path).c_str())});
        }
        if (stick) b.push_back({stickAction[h], path((top + "/input/thumbstick").c_str())});
    }
    XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, path(profile),
                                           uint32_t(b.size()), b.data()};
    XrResult r = CALL(xrSuggestInteractionProfileBindings)(instance, &s);
    printf("suggest %s: %zu bindings, result %d\n", profile, b.size(), r);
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
static XrSpace reference(XrReferenceSpaceType type) {
    XrReferenceSpaceCreateInfo info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO, nullptr, type, {{0, 0, 0, 1}, {0, 0, 0}}};
    XrSpace s;
    XR(CALL(xrCreateReferenceSpace)(session, &info, &s));
    return s;
}

struct Seen {
    std::string profile[2];
    // selectActive is Chromium's test for an input source: the trigger button is there.
    bool selectActive[2], selectPressed[2], squeeze[2], grasp[2], stick[2], menu[2], jointsActive[2];
    float select[2];
    XrSpaceLocation gripInView[2], gripInFloor[2], viewInFloor, viewInLocal;
    int distinct[2];
};

static Seen observe() {
    Seen s{};
    XrTime t = now();
    for (int h = 0; h < 2; ++h) {
        XrInteractionProfileState p{XR_TYPE_INTERACTION_PROFILE_STATE};
        XR(CALL(xrGetCurrentInteractionProfile)(session, hands[h], &p));
        s.profile[h] = str(p.interactionProfile);
        const Pressed trigger = read(h, TRIGGER);
        s.selectActive[h] = trigger.present;
        s.selectPressed[h] = trigger.pressed;
        s.select[h] = trigger.value;
        s.squeeze[h] = read(h, SQUEEZE).present;
        s.grasp[h] = read(h, GRASP).present;
        s.menu[h] = read(h, MENU).pressed;
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, stickAction[h], XR_NULL_PATH};
        XrActionStateVector2f axis{XR_TYPE_ACTION_STATE_VECTOR2F};
        XR(CALL(xrGetActionStateVector2f)(session, &get, &axis));
        s.stick[h] = axis.isActive;
        s.gripInView[h] = {XR_TYPE_SPACE_LOCATION};
        XR(CALL(xrLocateSpace)(grip[h], view, t, &s.gripInView[h]));
        s.gripInFloor[h] = {XR_TYPE_SPACE_LOCATION};
        XR(CALL(xrLocateSpace)(grip[h], floorSpace, t, &s.gripInFloor[h]));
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
    s.viewInFloor = {XR_TYPE_SPACE_LOCATION};
    XR(CALL(xrLocateSpace)(view, floorSpace, t, &s.viewInFloor));
    s.viewInLocal = {XR_TYPE_SPACE_LOCATION};
    XR(CALL(xrLocateSpace)(view, local, t, &s.viewInLocal));
    return s;
}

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

static const char *touch = "/interaction_profiles/oculus/touch_controller";
static const char *bare = "/interaction_profiles/ext/hand_interaction_ext";

// What holds a hand's role: 2 a controller, 4 a bare hand, 0 nothing. With bit 8 the left controller is absent.
static int kindOf(int mode, int hand) {
    if ((mode & 2) && (hand || !(mode & 8))) return 2;
    return mode & 4;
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
    printf("mode %2d: profile=%s/%s select=%d/%d joints=%d/%d view y=%.2f local y=%.2f tracked=%d grip flags=%llx/%llx "
           "gripInView=(%.2f %.2f %.2f) events=%d\n",
           mode, brief(s.profile[0]).c_str(), brief(s.profile[1]).c_str(), s.selectActive[0], s.selectActive[1],
           s.jointsActive[0], s.jointsActive[1], s.viewInFloor.pose.position.y, s.viewInLocal.pose.position.y,
           !!(s.viewInFloor.locationFlags & tracked), (unsigned long long)s.gripInFloor[0].locationFlags,
           (unsigned long long)s.gripInFloor[1].locationFlags, s.gripInView[1].pose.position.x,
           s.gripInView[1].pose.position.y, s.gripInView[1].pose.position.z, profileEvents - before);

    CHECK(s.viewInFloor.locationFlags & valid, "head position valid");
    CHECK(!!(s.viewInFloor.locationFlags & tracked) == six, "head position tracked follows 6DoF");
    CHECK(s.viewInFloor.locationFlags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT, "head orientation tracked");
    CHECK(std::fabs(s.viewInFloor.pose.position.y - 1.6f) < .06f, "eye height %f", s.viewInFloor.pose.position.y);
    if (!six) CHECK(std::fabs(s.viewInLocal.pose.position.y) < .06f, "local y %f", s.viewInLocal.pose.position.y);
    for (int h = 0; h < 2; ++h) {
        const int kind = kindOf(mode, h);
        const bool controllers = kind == 2, bareHands = kind == 4, source = kind != 0;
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
            CHECK(s.profile[h] == (controllers ? touch : bare), "hand %d profile %s", h, s.profile[h].c_str());
            CHECK((f & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT) && (f & valid), "hand %d grip located", h);
            CHECK(!!(f & tracked) == (bareHands || six), "hand %d grip position tracked", h);
            // In front of the viewer whatever the heading.
            const XrVector3f &p = s.gripInView[h].pose.position;
            const float side = h ? .2f : -.2f;
            CHECK(p.z < -.3f && p.z > -.6f && std::fabs(p.x - side) < .1f && std::fabs(p.y + .3f) < .1f,
                  "hand %d grip in view (%f %f %f)", h, p.x, p.y, p.z);
        } else {
            CHECK(!(f & valid), "hand %d grip not located without a source", h);
        }
    }
    if (previous >= 0) {
        // The profile is latched when the source goes away, so only a change of kind raises the event.
        bool expect = false, same = true;
        for (int h = 0; h < 2; ++h) {
            const int was = kindOf(previous, h), is = kindOf(mode, h);
            expect |= is && was && is != was;
            same &= is == was;
        }
        if (expect) CHECK(profileEvents > before, "profile change event %d -> %d", previous, mode);
        if (same) CHECK(profileEvents == before, "no profile event %d -> %d", previous, mode);
    }
}

static void step(int mode, int previous) {
    store(steer, mode);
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

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const bool edges = !strcmp(argv[2], "edges"), late = !strcmp(argv[2], "late");
    const bool on = edges || late || !strcmp(argv[2], "on");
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
    // Chromium enables and suggests these two when the runtime lists them. Their devices are not the
    // scripted ones, so a Touch must still come out as oculus/touch_controller.
    const bool plus = lists("XR_META_touch_controller_plus"), pro = lists("XR_FB_touch_controller_pro");
    if (plus) wanted.push_back("XR_META_touch_controller_plus");
    if (pro) wanted.push_back("XR_FB_touch_controller_pro");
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
    for (int h = 0; h < 2; ++h) {
        const std::string prefix = std::string(handName[h]) + "_controller_";
        XrActionSetCreateInfo asci{XR_TYPE_ACTION_SET_CREATE_INFO};
        snprintf(asci.actionSetName, sizeof(asci.actionSetName), "%s_action_set", handName[h]);
        strcpy(asci.localizedActionSetName, asci.actionSetName);
        XR(CALL(xrCreateActionSet)(instance, &asci, &actionSet[h]));
        const auto action = [&](const std::string &name, XrActionType type) {
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            snprintf(info.actionName, sizeof(info.actionName), "%s%s", prefix.c_str(), name.c_str());
            strcpy(info.localizedActionName, info.actionName);
            info.actionType = type;  // No subaction paths: the set is the hand.
            XrAction a;
            XR(CALL(xrCreateAction)(actionSet[h], &info, &a));
            return a;
        };
        for (int b = 0; b < BUTTONS; ++b) {
            for (int k = 0; k < KINDS; ++k) {
                button[h][b][k] = action(std::string(buttonName[b]) + "_button_" + kindName[k],
                                         k == VALUE ? XR_ACTION_TYPE_FLOAT_INPUT : XR_ACTION_TYPE_BOOLEAN_INPUT);
            }
        }
        stickAction[h] = action("thumbstick_axis", XR_ACTION_TYPE_VECTOR2F_INPUT);
        gripAction[h] = action("grip_pose", XR_ACTION_TYPE_POSE_INPUT);
        aimAction[h] = action("aim_pose", XR_ACTION_TYPE_POSE_INPUT);
    }
    suggest("/interaction_profiles/khr/simple_controller", simpleBinds, false);
    suggest(touch, touchBinds, true);
    if (plus) suggest("/interaction_profiles/meta/touch_controller_plus", touchBinds, true);
    if (pro) suggest("/interaction_profiles/facebook/touch_controller_pro", touchBinds, true);
    suggest(bare, bareBinds, false);
    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO, nullptr, 2, actionSet};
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
    } else {
        // Every state, then every transition between kinds of source, in one session. 8 and 9 are
        // 0 and 1: the single-controller bit means nothing without the controller bit.
        const int order[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                             4, 2, 0, 4, 0, 2, 6, 2, 7, 0, 10, 2, 10, 14, 4, 14, 6, 15, 0, 14, 0};
        int previous = -1;
        for (int mode : order) {
            step(mode, previous);
            previous = mode;
        }
        // Select must pulse to full scale for each kind of source, and the 6DoF head must move.
        for (int mode : {3, 5}) {
            store(steer, mode);
            usleep(70000);
            float low = 1, high = 0, moved = 0;
            XrVector3f first{};
            int pressed = 0, released = 0;
            for (int i = 0; i < 110; ++i) {
                syncActions();
                Seen s = observe();
                low = std::fmin(low, s.select[0]);
                high = std::fmax(high, s.select[0]);
                ++(s.selectPressed[0] ? pressed : released);
                const XrVector3f &p = s.viewInFloor.pose.position;
                if (!i) first = p;
                moved = std::fmax(moved, std::hypot(p.x - first.x, p.z - first.z));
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
        }
    }

    for (int h = 0; h < 2; ++h) {
        if (tracker[h]) XR(CALL(xrDestroyHandTrackerEXT)(tracker[h]));
    }
    XR(CALL(xrDestroySession)(session));
    XR(CALL(xrDestroyInstance)(instance));
    printf("%s mode=%s failures=%d\n", failures ? "FAILED" : "PASSED", argv[2], failures);
    return failures ? 1 : 0;
}
