// SPDX-License-Identifier: Apache-2.0
// VK_LAYER_GOREVIVAL_yield: make an unmodified application's GPU work give way to the compositor.
//
// The Qualcomm driver for the Adreno 530 (512.384) lets a higher-priority context take the GPU
// only where its command stream waits for the GPU to go idle. It writes such a wait at every
// render-pass boundary and after vkCmdWriteTimestamp inside a render pass, and nothing between
// plain draws (../driver-tests/offdevice/RESULTS.md). This layer adds the waits:
//
//   stamp   after every Nth draw of a render pass, a timestamp is written into a query pool the
//           layer owns, before the next draw is recorded;
//   split   a small non-indexed draw (3 to 6 vertices: a full-screen pass) is recorded as K
//           draws, each scissored to one horizontal strip, with a timestamp between them.
//
// Controls, read once per device: every (N), split (K), budget (strips one subpass may be given), log
// (0/1), proc and notproc (text: act only in, or not in, a process whose name contains it) and live
// (0/1). Each has three sources, and for each control the first that has it wins: the environment
// variable GO_YIELD_<NAME>, the token <name>=<value> on the one line of the control file (on Android
// /data/local/tmp/goyield.conf; anywhere, the file GO_YIELD_CONF names), the Android system property
// debug.go.yield.<name>. With N, K and live off, or in a process the process controls rule out, the
// layer hands the application the next layer's own device functions and does nothing.
// A device created with live set is active whatever N and K are, with everything split mode needs in
// place, and reads N, K and the budget again about twice a second, from the file and the properties,
// in its queue-submit and present hooks (pollLive). A recording takes the three values when it begins
// and keeps them to its end.
// One line is logged per vkCreateDevice (logcat tag GoYield) with the process name and pid, saying
// whether the layer is active for that device and why not when it is not, and which controls the file
// gave; one per change of a live device's values, with their sources; one for a control file that was
// found and could not be taken, at vkCreateDevice and when a live device's file stops being taken.
// Built with -DGOYIELD_HAL the same code is a driver module that wraps the real one (end of file).
// README.md has the design, the limits and the test evidence.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include "yield_logic.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#ifdef __ANDROID__
#include <android/log.h>
#include <sys/system_properties.h>
#endif

#define LAYER_NAME "VK_LAYER_GOREVIVAL_yield"
#define EXPORT extern "C" __attribute__((visibility("default"))) VKAPI_ATTR

namespace {
using namespace goyield;

// Who is running this code: the first string of /proc/self/cmdline (on Android the process name, for
// example org.chromium.chrome:privileged_process0) and the pid. Every log line starts with both, and the
// per-process switch tests the name. It is read again whenever the pid is not the one last seen (a process
// forked from one that had the code loaded) and at every vkCreateDevice (a process renamed since). The one
// before is never freed: another thread may be printing it, and there are as many as the process had names.
struct Identity {
    int pid = 0;
    char name[160] = "";
};
std::atomic<const Identity *> g_identity{nullptr};
const Identity &identity(bool readAgain = false) {
    const Identity *seen = g_identity.load(std::memory_order_acquire);
    int pid = int(getpid());
    if (seen && seen->pid == pid && !readAgain) return *seen;
    Identity now;
    now.pid = pid;
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char bytes[sizeof now.name];
        ssize_t n = read(fd, bytes, sizeof bytes);
        close(fd);
        if (n > 0) firstString(bytes, size_t(n), now.name, sizeof now.name);
    }
    if (seen && seen->pid == now.pid && !strcmp(seen->name, now.name)) return *seen;
    const Identity *kept = new Identity(now);
    g_identity.store(kept, std::memory_order_release);
    return *kept;
}

void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char *fmt, ...) {
    const Identity &who = identity();
    char text[1536];
    int n = snprintf(text, sizeof text, "%s(%d): ", who.name[0] ? who.name : "?", who.pid);
    va_list a;
    va_start(a, fmt);
    if (n > 0 && size_t(n) < sizeof text) vsnprintf(text + n, sizeof text - size_t(n), fmt, a);
    va_end(a);
#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_INFO, "GoYield", text);
#else
    fprintf(stderr, "GoYield: %s\n", text);
#endif
}
// The control file. On Android it has a fixed place, which any process can reach on a build that does not enforce
// (the directory is searchable by everyone; the file must be readable by everyone, mode 644), and GO_YIELD_CONF
// names another. Elsewhere there is one only when GO_YIELD_CONF names it. Build with -DGOYIELD_CONF='""' for a
// layer that looks for no file unless the variable names one.
#ifndef GOYIELD_CONF
#ifdef __ANDROID__
#define GOYIELD_CONF "/data/local/tmp/goyield.conf"
#else
#define GOYIELD_CONF ""
#endif
#endif
const char *confPath() {
    const char *e = getenv("GO_YIELD_CONF");
    return e && *e ? e : GOYIELD_CONF;
}
// The path as a log line shows it. A line has room for 1535 characters and the list of sources for 699; a path
// that GO_YIELD_CONF made longer than that pushed the reason, or the lists of keys, off the end of the line. A
// path of more than kShownPathMax characters is shown as "..." and its last kShownPathMax - 3 characters.
constexpr size_t kShownPathMax = 200;
std::string shownPath(const std::string &path) {
    return path.size() <= kShownPathMax ? path : "..." + path.substr(path.size() - (kShownPathMax - 3));
}
// Read the file once: open, fstat, one read, close. No lock, no stdio. A link at that name is not followed, and
// what is there is read only when it is a plain file: a pipe is not waited for, and a pipe, a device or a directory
// is not read at all (a pipe that held a whole line was read, and emptied, before the fstat was here). CONF_ABSENT
// when there is no such file, which is the usual case and is not logged; CONF_BAD, with the reason in why, when it
// is there and cannot be taken whole (yield_logic.h).
enum ConfRead : uint8_t { CONF_ABSENT, CONF_OK, CONF_BAD };
ConfRead readConf(const char *path, FileControls *out, char *why, size_t whySize) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    if (fd < 0) {
        if (errno == ENOENT || errno == ENOTDIR) return CONF_ABSENT;
        if (why && whySize) {
            if (errno == ELOOP) snprintf(why, whySize, "it is a symbolic link");
            else snprintf(why, whySize, "it cannot be opened (%s)", strerror(errno));
        }
        return CONF_BAD;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        if (why && whySize) snprintf(why, whySize, "it is not a plain file");
        return CONF_BAD;
    }
    char text[kConfMax + 1];   // one byte more than a file may have, to see that it has more
    ssize_t n = read(fd, text, sizeof text);
    int err = errno;
    close(fd);
    if (n < 0) {
        if (why && whySize) snprintf(why, whySize, "it cannot be read (%s)", strerror(err));
        return CONF_BAD;
    }
    return parseControlFile(text, size_t(n), out, why, whySize) ? CONF_OK : CONF_BAD;
}

const char *const kVariable[K_COUNT] = {"GO_YIELD_EVERY", "GO_YIELD_SPLIT", "GO_YIELD_BUDGET", "GO_YIELD_LIVE",
                                        "GO_YIELD_LOG",   "GO_YIELD_PROC",  "GO_YIELD_NOTPROC"};
#ifdef __ANDROID__
const char *const kProperty[K_COUNT] = {"debug.go.yield.every", "debug.go.yield.split", "debug.go.yield.budget", "debug.go.yield.live",
                                        "debug.go.yield.log",   "debug.go.yield.proc",  "debug.go.yield.notproc"};
#endif
// The text of control k and where it came from: the environment variable when it is set and not empty, else the
// control file when it has the key (file is null when there is none), else the Android property when it is not
// empty. out is always terminated; a control no source has gives the empty string. A source that has the control
// is not followed by a look at the next one: a key the file gives costs no property read.
template <size_t N> Source controlText(uint8_t k, const FileControls *file, char (&out)[N]) {
    out[0] = 0;
    const char *e = getenv(kVariable[k]);
    if (e && *e) {
        snprintf(out, N, "%s", e);
        return FROM_ENVIRONMENT;
    }
    if (file && file->sets(k)) {
        if (k < K_PROC) snprintf(out, N, "%u", file->num[k]);
        else snprintf(out, N, "%s", file->text[k - K_PROC]);
        return FROM_FILE;
    }
#ifdef __ANDROID__
    char v[PROP_VALUE_MAX] = {0};
    if (__system_property_get(kProperty[k], v) > 0) {
        snprintf(out, N, "%s", v);
        return FROM_PROPERTY;
    }
#endif
    return FROM_NOWHERE;
}
// A number control (k below K_PROC), limited as that control is.
uint32_t control(uint8_t k, const FileControls *file, Source *from) {
    char v[128];
    *from = controlText(k, file, v);
    return parseControl(v, controlMax(k));
}
// For the device line, when the file gave a control: which controls each source gave, in the order in which the
// sources win, as " controls: environment (log), file /data/local/tmp/goyield.conf (every split live), property
// (budget)". Empty when the file gave none.
void describeSources(const Source from[K_COUNT], const char *path, char *out, size_t size) {
    out[0] = 0;
    bool file = false;
    for (int k = 0; k < K_COUNT; ++k) file = file || from[k] == FROM_FILE;
    if (!file || size < 2) return;
    size_t n = size_t(snprintf(out, size, " controls:"));
    bool first = true;
    for (Source s : {FROM_ENVIRONMENT, FROM_FILE, FROM_PROPERTY}) {
        bool any = false;
        for (int k = 0; k < K_COUNT; ++k) {
            if (from[k] != s || n >= size) continue;
            if (!any) n += size_t(snprintf(out + n, size - n, "%s %s%s%s (", first ? "" : ",", sourcesName(sourceBit(s)), s == FROM_FILE ? " " : "", s == FROM_FILE ? path : ""));
            if (n < size) n += size_t(snprintf(out + n, size - n, "%s%s", any ? " " : "", controlKeyName(uint8_t(k))));
            any = true;
        }
        if (any && n < size) n += size_t(snprintf(out + n, size - n, ")"));
        first = first && !any;
    }
}

#ifdef GOYIELD_HAL
// Built as a driver module that wraps the real one (see the end of this file), the code sits
// below the loader. The loader overwrites the first word of every dispatchable object after this
// code has seen it, so objects are known by their handles: the instance and its physical devices
// lead to the instance, the device and its queues to the device.
inline void *keyOf(const void *object) { return const_cast<void *>(object); }
#else
// The loader writes the same pointer at the start of every dispatchable object of one instance
// or one device (Android: hwvulkan_dispatch_t; desktop: the loader's dispatch table).
inline void *keyOf(const void *object) { return *static_cast<void *const *>(object); }
#endif

// ---------------------------------------------------------------------------------------------
// Next-layer functions

#define INSTANCE_FUNCS(X) \
    X(DestroyInstance) X(EnumerateDeviceExtensionProperties) X(GetPhysicalDeviceQueueFamilyProperties) X(EnumeratePhysicalDevices)
#define DEVICE_FUNCS(X)                                                                                                  \
    X(DestroyDevice) X(CreateQueryPool) X(DestroyQueryPool) X(CmdResetQueryPool) X(CmdWriteTimestamp) X(CmdSetScissor)   \
    X(CmdDraw) X(CmdDrawIndexed) X(CmdDrawIndirect) X(CmdDrawIndexedIndirect) X(CmdDrawIndirectCount)                    \
    X(CmdDrawIndexedIndirectCount) X(CmdDrawIndirectCountKHR) X(CmdDrawIndexedIndirectCountKHR)                          \
    X(CmdBeginRenderPass) X(CmdNextSubpass) X(CmdEndRenderPass) X(CmdBeginRenderPass2) X(CmdNextSubpass2)                \
    X(CmdEndRenderPass2) X(CmdBeginRenderPass2KHR) X(CmdNextSubpass2KHR) X(CmdEndRenderPass2KHR) X(CmdExecuteCommands)   \
    X(CmdBindPipeline) X(CmdBeginQuery) X(CmdEndQuery) X(CreateGraphicsPipelines) X(DestroyPipeline)                     \
    X(CreateRenderPass) X(CreateRenderPass2) X(CreateRenderPass2KHR) X(DestroyRenderPass) X(CreateShaderModule)          \
    X(DestroyShaderModule) X(AllocateCommandBuffers) X(FreeCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer)     \
    X(CreateCommandPool) X(DestroyCommandPool) X(ResetCommandPool) X(QueueSubmit) X(QueuePresentKHR)                     \
    X(GetDeviceQueue) X(GetDeviceQueue2)

struct InstanceTable {
#define X(n) PFN_vk##n n = nullptr;
    INSTANCE_FUNCS(X)
#undef X
};
typedef VkResult(VKAPI_PTR *PFN_ReleaseImage)(VkQueue, uint32_t, const VkSemaphore *, VkImage, int *);   // vkQueueSignalReleaseImageANDROID
struct DeviceTable {
#define X(n) PFN_vk##n n = nullptr;
    DEVICE_FUNCS(X)
#undef X
    PFN_ReleaseImage QueueSignalReleaseImageANDROID = nullptr;
};

struct InstanceData {
    VkInstance instance{};
    PFN_vkGetInstanceProcAddr next = nullptr;
    InstanceTable t;
};

struct Counters {
    uint64_t draws = 0, stamps = 0, queries = 0, split = 0, strips = 0;
    uint64_t noStamp[R_COUNT] = {}, noSplit[R_COUNT] = {};
};
struct Totals {
    std::atomic<uint64_t> draws{0}, stamps{0}, queries{0}, split{0}, strips{0}, submits{0}, presents{0};
    std::atomic<uint64_t> noStamp[R_COUNT], noSplit[R_COUNT];
    Totals() {
        for (auto &a : noStamp) a = 0;
        for (auto &a : noSplit) a = 0;
    }
};
struct QPool {
    VkQueryPool pool{};
    uint32_t cap = 0;
};

struct DeviceData {
    VkDevice device{};
    PFN_vkGetDeviceProcAddr next = nullptr;
    DeviceTable t;
    // Fixed at vkCreateDevice.
    Config cfg;              // what the controls said then; cfg.log is the log control for the device's life
    bool on = false;         // the layer acts for this device: its hooks are in the application's way
    bool prepared = false;   // what split mode needs is kept: shader modules, pipelines, the scissor (K set then, or live)
    bool live = false;       // the values below are read again while the device lives
    std::string conf;        // the control file's path, or empty when there is none to look for
    std::string confShown;   // the path as the log lines show it: whole, or its end when it is long (shownPath)
    // Written at vkCreateDevice, then by the one thread polling:
    bool confSeen = false;      // the file was read whole at least once
    bool confRefused = false;   // the last reading found a file and did not take it, or found a file it had taken gone
    uint64_t liveIntervalNs = 0;
    // every, split and the budget control as a recording takes them at vkBeginCommandBuffer (packValues). Written
    // at vkCreateDevice and, for a live device, by pollLive.
    std::atomic<uint64_t> values{0};
    LivePoll livePoll;                   // which call reads them again: one thread at a time, once per interval
    std::vector<bool> familyHasTimestamps;
    Totals totals;
    std::atomic<uint32_t> wantedCap{0};   // the largest query pool a recording of this device asked for

    std::shared_mutex mx;   // the maps and the idle pools below
    std::unordered_map<VkPipeline, PipeInfo> pipelines;
    std::unordered_map<VkRenderPass, std::shared_ptr<const PassInfo>> passes;
    std::unordered_map<VkShaderModule, bool> moduleMayWrite;
    std::unordered_map<VkCommandPool, uint32_t> poolFamily;
    std::vector<QPool> idlePools;
};

// What the layer knows of one command buffer. Vulkan makes the application serialize all use of
// a command buffer, so the fields need no lock; the map that finds the state does.
struct CbState {
    DeviceData *dev = nullptr;
    VkCommandBuffer cb{};
    VkCommandPool pool{};
    bool primary = true, timestamps = false;

    // this recording
    uint32_t every = 0, split = 0, budget = kBudgetDefault;   // the device's values when the recording began
    bool yieldOk = false;          // inside a subpass of this primary command buffer whose draws are recorded inline
    uint8_t whyNot = R_NOPASS;
    uint32_t views = 1;            // queries one timestamp takes in the current subpass
    uint32_t subpass = 0;
    uint32_t sinceWait = 0;        // draws since the last point where the GPU drains
    uint32_t activeQueries = 0;
    VkRect2D area{};
    std::shared_ptr<const PassInfo> pass;

    PipeInfo pipe;                 // the bound graphics pipeline (skip == R_PIPELINE when none or unknown)
    bool appValid = false, curValid = false;
    VkRect2D app{}, cur{};         // the scissor the application last set; the scissor the driver holds

    uint32_t stripsInSubpass = 0;  // strips the current subpass was given (of its budget)

    QPool q;                       // owned by this command buffer between recordings
    uint32_t wantCap = kQueriesFirst;   // the size its pool should have at the next recording
    QueryCursor cursor;
    bool resetDone = false, ranOut = false;
    Counters n;
};

// The lock and the three maps live in an object that is never destroyed. A process may still call Vulkan
// while it exits: a teardown registered with atexit before this library was loaded runs after this library's
// own exit handlers, and another thread may be recording when exit() is called. With ordinary globals those
// calls found a destroyed lock (bionic aborts: "pthread_mutex_lock called on a destroyed mutex").
struct Globals {
    std::shared_mutex mx;   // the three maps
    std::unordered_map<void *, InstanceData *> instances;
    std::unordered_map<void *, DeviceData *> devices;
    std::unordered_map<VkCommandBuffer, CbState *> cbs;
};
Globals &g_all = *new Globals;
std::shared_mutex &g_mx = g_all.mx;
std::unordered_map<void *, InstanceData *> &g_instances = g_all.instances;
std::unordered_map<void *, DeviceData *> &g_devices = g_all.devices;
std::unordered_map<VkCommandBuffer, CbState *> &g_cbs = g_all.cbs;
std::atomic<uint64_t> g_epoch{1};   // changes whenever a device or a command buffer leaves the maps

InstanceData *instanceOf(const void *object) {
    std::shared_lock<std::shared_mutex> l(g_mx);
    auto it = g_instances.find(keyOf(object));
    if (it != g_instances.end()) return it->second;
    InstanceData *only = nullptr;   // a physical device the layer cannot place: right when the process has one instance
    for (auto &kv : g_instances) {
        if (only && only != kv.second) return nullptr;
        only = kv.second;
    }
    return only;
}
struct DeviceCache {
    void *key = nullptr;
    DeviceData *d = nullptr;
    uint64_t epoch = 0;
};
struct CbCache {
    VkCommandBuffer cb{};
    CbState *s = nullptr;
    uint64_t epoch = 0;
};
thread_local DeviceCache t_device;
thread_local CbCache t_cb;

DeviceData *deviceOf(const void *object) {
    void *key = keyOf(object);
    uint64_t e = g_epoch.load(std::memory_order_acquire);
    if (t_device.key == key && t_device.epoch == e) return t_device.d;
    std::shared_lock<std::shared_mutex> l(g_mx);
    auto it = g_devices.find(key);
    if (it != g_devices.end()) {
        t_device = {key, it->second, e};
        return it->second;
    }
#ifdef GOYIELD_HAL
    // An object the layer was not shown (a queue fetched while the layer was off): right when the process has one device.
    DeviceData *only = nullptr;
    for (auto &kv : g_devices) {
        if (only && only != kv.second) return nullptr;
        only = kv.second;
    }
    return only;
#else
    return nullptr;
#endif
}
// Null for a command buffer of a device the layer is switched off for.
inline CbState *stateOf(VkCommandBuffer cb) {
    uint64_t e = g_epoch.load(std::memory_order_acquire);
    if (t_cb.cb == cb && t_cb.epoch == e) return t_cb.s;
    std::shared_lock<std::shared_mutex> l(g_mx);
    auto it = g_cbs.find(cb);
    if (it == g_cbs.end()) return nullptr;
    t_cb = {cb, it->second, e};
    return it->second;
}

// ---------------------------------------------------------------------------------------------
// Counters and the log line

void flush(CbState &s) {
    Totals &t = s.dev->totals;
    auto add = [](std::atomic<uint64_t> &a, uint64_t &v) {
        if (v) a.fetch_add(v, std::memory_order_relaxed);
        v = 0;
    };
    add(t.draws, s.n.draws);
    add(t.stamps, s.n.stamps);
    add(t.queries, s.n.queries);
    add(t.split, s.n.split);
    add(t.strips, s.n.strips);
    for (int i = 0; i < R_COUNT; ++i) {
        add(t.noStamp[i], s.n.noStamp[i]);
        add(t.noSplit[i], s.n.noSplit[i]);
    }
}
inline uint64_t monotonicNs() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}
// One line: the values in force, the CLOCK_MONOTONIC time in nanoseconds, and the counters since the device was
// created. The counters only grow, so the difference of two lines is what happened between them. A "changed" line
// also says where the three values came from (from=file, from=property, from=file+property, ...).
void summary(DeviceData &d, const char *when, uint64_t now = monotonicNs(), const char *from = nullptr) {
    const Config v = unpackValues(d.values.load(std::memory_order_relaxed));
    char a[512] = "", b[512] = "";
    size_t na = 0, nb = 0;
    for (int i = 1; i < R_COUNT; ++i) {
        uint64_t x = d.totals.noStamp[i].load(std::memory_order_relaxed), y = d.totals.noSplit[i].load(std::memory_order_relaxed);
        if (x && na < sizeof a) na += snprintf(a + na, sizeof a - na, " %s=%llu", reasonName(i), (unsigned long long)x);
        if (y && nb < sizeof b) nb += snprintf(b + nb, sizeof b - nb, " %s=%llu", reasonName(i), (unsigned long long)y);
    }
    say("%s every=%u split=%u budget=%u%s%s t=%llu submits=%llu presents=%llu draws=%llu stamps=%llu queries=%llu split_draws=%llu strips=%llu unstamped:%s uncut:%s",
        when, v.every, v.split, v.budget, from ? " from=" : "", from ? from : "", (unsigned long long)now, (unsigned long long)d.totals.submits.load(), (unsigned long long)d.totals.presents.load(),
        (unsigned long long)d.totals.draws.load(), (unsigned long long)d.totals.stamps.load(), (unsigned long long)d.totals.queries.load(),
        (unsigned long long)d.totals.split.load(), (unsigned long long)d.totals.strips.load(), na ? a : " none", nb ? b : " none");
}
constexpr uint64_t kLogEvery = 120;   // frames: presents when the device presents, queue submits otherwise

// The three values of a live device as their sources have them now, each from the first source that has it, and
// in *from which sources those were. *c holds the values in force when it is called. The control file is opened
// once per call, also when it was not there before, so a sweep can start by writing it. False, with nothing
// touched, when a file this device has read before is gone, was caught half written or cannot be taken for another
// reason: the values then stay as they are, and do not fall back to the properties for the moment between two
// writes of the file.
// A reading that does not take the file says so in one line, whatever the log control says, when the reading
// before it took the file or found none; the readings after it say nothing until a file has been taken again. So
// an operator who removes the file, or writes one the layer refuses, sees why the device does not follow, and a
// file that stays broken costs one line, not one per reading.
bool readLiveValues(DeviceData &d, Config *c, uint8_t *from) {
    FileControls text;
    const FileControls *file = nullptr;
    if (!d.conf.empty()) {
        char bad[200] = "";
        const ConfRead r = readConf(d.conf.c_str(), &text, bad, sizeof bad);
        if (r == CONF_OK) {
            file = &text;
            d.confSeen = true;
            d.confRefused = false;
        } else if (d.confSeen) {
            if (!d.confRefused)
                say("control file %s ignored: %s; this device keeps every=%u split=%u budget=%u", d.confShown.c_str(),
                    r == CONF_ABSENT ? "it is not there any more" : bad, c->every, c->split, c->budget);
            d.confRefused = true;
            return false;
        } else if (r == CONF_BAD) {   // this device has taken no file yet: the other sources rule, as at vkCreateDevice
            if (!d.confRefused) say("control file %s ignored: %s", d.confShown.c_str(), bad);
            d.confRefused = true;
        } else
            d.confRefused = false;   // no file, and none taken before: the usual case
    }
    Source s[3];
    const uint32_t every = control(K_EVERY, file, &s[0]), split = control(K_SPLIT, file, &s[1]), budget = control(K_BUDGET, file, &s[2]);
    *c = makeConfig(every, split, c->log, budget);
    *from = uint8_t(sourceBit(s[0]) | sourceBit(s[1]) | sourceBit(s[2]));
    return true;
}
// A live device: read the values again when the interval has passed, and log a change. Called from the
// queue-submit and present hooks and from nowhere else; nothing on a recording path reads a property, a file or
// the clock. A recording that began before the change keeps the values it began with.
void pollLive(DeviceData &d) {
    uint64_t now = monotonicNs();
    if (!d.livePoll.begin(now, d.liveIntervalNs)) return;   // too soon, or another thread is reading
    const Config was = unpackValues(d.values.load(std::memory_order_relaxed), d.cfg.log);
    Config next = was;
    uint8_t from = 0;
    if (readLiveValues(d, &next, &from)) {
        d.values.store(packValues(next), std::memory_order_relaxed);
        if (!sameValues(was, next)) summary(d, "changed", now, sourcesName(from));   // whatever the log control says
    }
    d.livePoll.end();
}

// ---------------------------------------------------------------------------------------------
// Query pools
//
// One pool per primary command buffer, made when the command buffer first begins a render pass.
// It is reset by a vkCmdResetQueryPool recorded just before that render pass begins (a reset is
// not allowed inside one), queries are handed out in order and never twice in a recording, and a
// recording that runs out stops stamping, is counted, and gets a larger pool next time. The device
// remembers the largest size asked for, and a command buffer allocated later starts there (up to
// kQueriesFreshMax), so an application that frees its command buffers every frame grows too.
// A pool is only ever written by its own command buffer, so it is free whenever the command
// buffer is: when it is freed or its command pool destroyed the pool goes to a per-device idle
// list, so an application that allocates command buffers every frame costs no pool per frame.

QPool takePool(DeviceData &d, uint32_t cap) {
    {
        std::unique_lock<std::shared_mutex> l(d.mx);
        for (size_t i = 0; i < d.idlePools.size(); ++i)
            if (d.idlePools[i].cap == cap) {
                QPool p = d.idlePools[i];
                d.idlePools[i] = d.idlePools.back();
                d.idlePools.pop_back();
                return p;
            }
    }
    QPool p;
    VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    ci.queryCount = cap;
    if (d.t.CreateQueryPool(d.device, &ci, nullptr, &p.pool) != VK_SUCCESS) return QPool{};
    p.cap = cap;
    return p;
}
void givePool(DeviceData &d, QPool &p) {
    if (!p.pool) return;
    {
        std::unique_lock<std::shared_mutex> l(d.mx);
        if (d.idlePools.size() < 64) {
            d.idlePools.push_back(p);
            p = QPool{};
            return;
        }
    }
    d.t.DestroyQueryPool(d.device, p.pool, nullptr);
    p = QPool{};
}
// A recording that ran out: its command buffer wants a larger pool, and the device remembers the size.
void learn(CbState &s) {
    if (!s.ranOut) return;
    s.ranOut = false;
    s.wantCap = grownCapacity(s.wantCap);
    std::atomic<uint32_t> &most = s.dev->wantedCap;
    for (uint32_t seen = most.load(std::memory_order_relaxed); seen < s.wantCap && !most.compare_exchange_weak(seen, s.wantCap, std::memory_order_relaxed);) {}
}
// Called outside a render pass, before one begins whose draws are recorded inline.
void prepareQueries(CbState &s) {
    if (s.resetDone || !s.primary || !s.timestamps) return;
    if (!s.every && !s.split) return;   // a live device whose values were both off when this recording began
    DeviceData &d = *s.dev;
    learn(s);
    uint32_t want = s.wantCap;
    if (!s.q.pool || s.q.cap != want) {
        givePool(d, s.q);
        s.q = takePool(d, want);
    }
    s.cursor = QueryCursor{};
    if (!s.q.pool) return;
#ifndef GOYIELD_NEGATIVE_CONTROL   // the test build without the reset must make the validation layers object
    d.t.CmdResetQueryPool(s.cb, s.q.pool, 0, s.q.cap);
#endif
    s.cursor.cap = s.q.cap;
    s.resetDone = true;
}
inline bool stamp(CbState &s) {
    uint32_t first;
    if (!s.cursor.take(s.views, &first)) {
        s.ranOut = true;
        return false;
    }
    s.dev->t.CmdWriteTimestamp(s.cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.q.pool, first);
    ++s.n.stamps;
    s.n.queries += s.views;
    s.sinceWait = 0;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Recording state

void resetRecording(CbState &s) {
    flush(s);
    const Config v = unpackValues(s.dev->values.load(std::memory_order_relaxed));
    s.every = v.every;
    s.split = v.split;
    s.budget = v.budget;
    s.yieldOk = false;
    s.whyNot = s.primary ? R_NOPASS : R_SECONDARY;
    s.views = 1;
    s.subpass = 0;
    s.sinceWait = 0;
    s.activeQueries = 0;
    s.pass.reset();
    s.pipe = PipeInfo{};
    s.appValid = s.curValid = false;
    s.cursor = QueryCursor{};
    s.resetDone = false;
}
void enterSubpass(CbState &s, VkSubpassContents contents) {
    s.views = s.pass ? s.pass->views(s.subpass) : 1;
    s.sinceWait = 0;   // the driver drains the GPU at a pass boundary
    s.stripsInSubpass = 0;
    s.yieldOk = false;
    if (!s.primary || contents != VK_SUBPASS_CONTENTS_INLINE) s.whyNot = R_SECONDARY;
    else if (!s.pass) s.whyNot = R_NOPASS;
    else if (!s.timestamps) s.whyNot = R_NOTIMESTAMP;
    else if (!s.q.pool || !s.resetDone) s.whyNot = R_NOPOOL;
    else s.yieldOk = true;
}
void beginPass(CbState &s, VkRenderPass renderPass, const VkRect2D &area, VkSubpassContents contents) {
    DeviceData &d = *s.dev;
    {
        std::shared_lock<std::shared_mutex> l(d.mx);
        auto it = d.passes.find(renderPass);
        s.pass = it == d.passes.end() ? nullptr : it->second;
    }
    s.area = area;
    s.subpass = 0;
    enterSubpass(s, contents);
}
void endPass(CbState &s) {
    s.yieldOk = false;
    s.whyNot = R_NOPASS;
    s.pass.reset();
}

// The driver's scissor must be the pipeline's own when the layer made that pipeline's scissor
// dynamic, and the application's when the application made it dynamic and the layer has since
// written another. What the layer believes the driver holds (cur) ends at every bind of a pipeline
// whose scissor is not dynamic for the application (scissorAfterBind in yield_logic.h).
inline void syncScissor(CbState &s) {
    const VkRect2D *want = s.pipe.forced ? &s.pipe.staticScissor : (s.pipe.dynScissor && s.appValid ? &s.app : nullptr);
    if (!want || (s.curValid && sameRect(s.cur, *want))) return;
    s.dev->t.CmdSetScissor(s.cb, 0, 1, want);
    s.cur = *want;
    s.curValid = true;
}
inline void beforeDraw(CbState &s) {
    ++s.n.draws;
    if (s.dev->prepared) syncScissor(s);
    if (!s.every) return;
    if (!s.yieldOk) ++s.n.noStamp[s.whyNot];
    else if (s.sinceWait >= s.every && !stamp(s)) ++s.n.noStamp[R_EXHAUSTED];
}
inline void afterDraw(CbState &s) { ++s.sinceWait; }

// A candidate draw (splitCandidate): cut it into strips if every rule allows. False: record it as it came.
bool trySplit(CbState &s, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    DeviceData &d = *s.dev;
    uint8_t why = R_NONE;
    VkRect2D whole{}, inside{};
    uint32_t k = 0, stamps = 0;
    if (!s.yieldOk) why = s.whyNot;
    else if (s.pipe.skip != R_NONE) why = s.pipe.skip;
    else if (s.activeQueries) why = R_QUERY;
    else if (!s.pipe.forced && !s.appValid) why = R_SCISSOR;
    else {
        whole = s.pipe.forced ? s.pipe.staticScissor : s.app;
        if (!intersect(whole, s.area, &inside) || (k = stripCount(inside, s.split)) < 2) why = R_SMALL;
        else if (!withinStripBudget(s.stripsInSubpass, k, s.budget)) why = R_BUDGET;
        else {
            stamps = k - 1 + (s.sinceWait ? 1 : 0);   // one before the first strip unless the GPU has just drained
            if (!s.cursor.has(stamps * s.views)) {
                s.ranOut = true;
                why = R_EXHAUSTED;
            }
        }
    }
    if (why != R_NONE) {
        ++s.n.noSplit[why];
        return false;
    }
    ++s.n.draws;
    ++s.n.split;
    s.stripsInSubpass += k;
    if (s.sinceWait) stamp(s);
    for (uint32_t i = 0; i < k; ++i) {
        if (i) stamp(s);
        VkRect2D r = stripOf(inside, i, k);
        d.t.CmdSetScissor(s.cb, 0, 1, &r);
        d.t.CmdDraw(s.cb, vertexCount, instanceCount, firstVertex, firstInstance);
        ++s.n.strips;
    }
    d.t.CmdSetScissor(s.cb, 0, 1, &whole);   // what the application or its pipeline had
    s.cur = whole;
    s.curValid = true;
    s.sinceWait = s.every ? s.every : 1;   // the last strip is heavy: wait before whatever follows
    return true;
}

// ---------------------------------------------------------------------------------------------
// Device functions the layer takes

VKAPI_ATTR void VKAPI_CALL CmdDraw(VkCommandBuffer cb, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdDraw(cb, vertexCount, instanceCount, firstVertex, firstInstance);
    if (s->split && splitCandidate(vertexCount, instanceCount) && trySplit(*s, vertexCount, instanceCount, firstVertex, firstInstance))
        return;
    beforeDraw(*s);
    s->dev->t.CmdDraw(cb, vertexCount, instanceCount, firstVertex, firstInstance);
    afterDraw(*s);
}
VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cb, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdDrawIndexed(cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    beforeDraw(*s);
    s->dev->t.CmdDrawIndexed(cb, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    afterDraw(*s);
}
template <PFN_vkCmdDrawIndirect DeviceTable::*F>
VKAPI_ATTR void VKAPI_CALL CmdDrawIndirectT(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, uint32_t drawCount, uint32_t stride) {
    CbState *s = stateOf(cb);
    if (!s) return (deviceOf(cb)->t.*F)(cb, buffer, offset, drawCount, stride);
    beforeDraw(*s);
    (s->dev->t.*F)(cb, buffer, offset, drawCount, stride);
    afterDraw(*s);
}
template <PFN_vkCmdDrawIndirectCount DeviceTable::*F>
VKAPI_ATTR void VKAPI_CALL CmdDrawIndirectCountT(VkCommandBuffer cb, VkBuffer buffer, VkDeviceSize offset, VkBuffer countBuffer, VkDeviceSize countOffset,
                                      uint32_t maxDrawCount, uint32_t stride) {
    CbState *s = stateOf(cb);
    if (!s) return (deviceOf(cb)->t.*F)(cb, buffer, offset, countBuffer, countOffset, maxDrawCount, stride);
    beforeDraw(*s);
    (s->dev->t.*F)(cb, buffer, offset, countBuffer, countOffset, maxDrawCount, stride);
    afterDraw(*s);
}

VKAPI_ATTR void VKAPI_CALL CmdSetScissor(VkCommandBuffer cb, uint32_t first, uint32_t count, const VkRect2D *scissors) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdSetScissor(cb, first, count, scissors);
    s->dev->t.CmdSetScissor(cb, first, count, scissors);
    if (first == 0 && count >= 1) {
        s->app = s->cur = scissors[0];
        s->appValid = s->curValid = true;
    }
}
VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cb, VkPipelineBindPoint bindPoint, VkPipeline pipeline) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdBindPipeline(cb, bindPoint, pipeline);
    DeviceData &d = *s->dev;
    d.t.CmdBindPipeline(cb, bindPoint, pipeline);
    if (bindPoint != VK_PIPELINE_BIND_POINT_GRAPHICS || !d.prepared) return;
    {
        std::shared_lock<std::shared_mutex> l(d.mx);
        auto it = d.pipelines.find(pipeline);
        s->pipe = it == d.pipelines.end() ? PipeInfo{} : it->second;
    }
    scissorAfterBind(s->pipe, &s->appValid, &s->curValid);
}
VKAPI_ATTR void VKAPI_CALL CmdBeginQuery(VkCommandBuffer cb, VkQueryPool pool, uint32_t query, VkQueryControlFlags flags) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdBeginQuery(cb, pool, query, flags);
    ++s->activeQueries;
    s->dev->t.CmdBeginQuery(cb, pool, query, flags);
}
VKAPI_ATTR void VKAPI_CALL CmdEndQuery(VkCommandBuffer cb, VkQueryPool pool, uint32_t query) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdEndQuery(cb, pool, query);
    if (s->activeQueries) --s->activeQueries;
    s->dev->t.CmdEndQuery(cb, pool, query);
}
VKAPI_ATTR void VKAPI_CALL CmdExecuteCommands(VkCommandBuffer cb, uint32_t count, const VkCommandBuffer *cbs) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdExecuteCommands(cb, count, cbs);
    s->dev->t.CmdExecuteCommands(cb, count, cbs);
    // Vulkan: all state of the primary command buffer is undefined after secondary command buffers ran.
    s->pipe = PipeInfo{};
    s->appValid = s->curValid = false;
}

VKAPI_ATTR void VKAPI_CALL CmdBeginRenderPass(VkCommandBuffer cb, const VkRenderPassBeginInfo *begin, VkSubpassContents contents) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdBeginRenderPass(cb, begin, contents);
    if (contents == VK_SUBPASS_CONTENTS_INLINE) prepareQueries(*s);
    s->dev->t.CmdBeginRenderPass(cb, begin, contents);
    beginPass(*s, begin->renderPass, begin->renderArea, contents);
}
template <PFN_vkCmdBeginRenderPass2 DeviceTable::*F>
VKAPI_ATTR void VKAPI_CALL CmdBeginRenderPass2T(VkCommandBuffer cb, const VkRenderPassBeginInfo *begin, const VkSubpassBeginInfo *subpass) {
    CbState *s = stateOf(cb);
    if (!s) return (deviceOf(cb)->t.*F)(cb, begin, subpass);
    if (subpass->contents == VK_SUBPASS_CONTENTS_INLINE) prepareQueries(*s);
    (s->dev->t.*F)(cb, begin, subpass);
    beginPass(*s, begin->renderPass, begin->renderArea, subpass->contents);
}
VKAPI_ATTR void VKAPI_CALL CmdNextSubpass(VkCommandBuffer cb, VkSubpassContents contents) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdNextSubpass(cb, contents);
    s->dev->t.CmdNextSubpass(cb, contents);
    ++s->subpass;
    enterSubpass(*s, contents);
}
template <PFN_vkCmdNextSubpass2 DeviceTable::*F>
VKAPI_ATTR void VKAPI_CALL CmdNextSubpass2T(VkCommandBuffer cb, const VkSubpassBeginInfo *begin, const VkSubpassEndInfo *end) {
    CbState *s = stateOf(cb);
    if (!s) return (deviceOf(cb)->t.*F)(cb, begin, end);
    (s->dev->t.*F)(cb, begin, end);
    ++s->subpass;
    enterSubpass(*s, begin->contents);
}
VKAPI_ATTR void VKAPI_CALL CmdEndRenderPass(VkCommandBuffer cb) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.CmdEndRenderPass(cb);
    s->dev->t.CmdEndRenderPass(cb);
    endPass(*s);
}
template <PFN_vkCmdEndRenderPass2 DeviceTable::*F>
VKAPI_ATTR void VKAPI_CALL CmdEndRenderPass2T(VkCommandBuffer cb, const VkSubpassEndInfo *end) {
    CbState *s = stateOf(cb);
    if (!s) return (deviceOf(cb)->t.*F)(cb, end);
    (s->dev->t.*F)(cb, end);
    endPass(*s);
}

VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cb, const VkCommandBufferBeginInfo *info) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.BeginCommandBuffer(cb, info);
    resetRecording(*s);
    return s->dev->t.BeginCommandBuffer(cb, info);
}
VKAPI_ATTR VkResult VKAPI_CALL EndCommandBuffer(VkCommandBuffer cb) {
    CbState *s = stateOf(cb);
    if (!s) return deviceOf(cb)->t.EndCommandBuffer(cb);
    flush(*s);
    return s->dev->t.EndCommandBuffer(cb);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateCommandPool(VkDevice device, const VkCommandPoolCreateInfo *info, const VkAllocationCallbacks *alloc, VkCommandPool *out) {
    DeviceData &d = *deviceOf(device);
    VkResult r = d.t.CreateCommandPool(device, info, alloc, out);
    if (r == VK_SUCCESS && d.on) {
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.poolFamily[*out] = info->queueFamilyIndex;
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice device, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    DeviceData &d = *deviceOf(device);
    VkResult r = d.t.AllocateCommandBuffers(device, info, out);
    if (r != VK_SUCCESS || !d.on) return r;
    bool timestamps = false;
    {
        std::shared_lock<std::shared_mutex> l(d.mx);
        auto it = d.poolFamily.find(info->commandPool);
        timestamps = it != d.poolFamily.end() && it->second < d.familyHasTimestamps.size() && d.familyHasTimestamps[it->second];
    }
    std::unique_lock<std::shared_mutex> l(g_mx);
    for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
        auto *s = new CbState;
        s->dev = &d;
        s->cb = out[i];
        s->pool = info->commandPool;
        s->primary = info->level == VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        s->timestamps = timestamps;
        s->whyNot = s->primary ? R_NOPASS : R_SECONDARY;
        const Config v = unpackValues(d.values.load(std::memory_order_relaxed));
        s->every = v.every;
        s->split = v.split;
        s->budget = v.budget;
        s->wantCap = freshCapacity(d.wantedCap.load(std::memory_order_relaxed));
        CbState *&slot = g_cbs[out[i]];
        delete slot;   // a handle the driver reused without the layer seeing the free
        slot = s;
    }
    g_epoch.fetch_add(1, std::memory_order_release);
    return r;
}
// Take the states of the command buffers that match out of the map. The caller owns them.
template <class Match> std::vector<CbState *> removeStates(Match match) {
    std::vector<CbState *> gone;
    std::unique_lock<std::shared_mutex> l(g_mx);
    for (auto it = g_cbs.begin(); it != g_cbs.end();) {
        if (match(*it->second)) {
            gone.push_back(it->second);
            it = g_cbs.erase(it);
        } else
            ++it;
    }
    if (!gone.empty()) g_epoch.fetch_add(1, std::memory_order_release);
    return gone;
}
void retire(DeviceData &d, std::vector<CbState *> &gone) {
    for (CbState *s : gone) {
        flush(*s);
        learn(*s);
        givePool(d, s->q);
        delete s;
    }
}
VKAPI_ATTR void VKAPI_CALL FreeCommandBuffers(VkDevice device, VkCommandPool pool, uint32_t count, const VkCommandBuffer *cbs) {
    DeviceData &d = *deviceOf(device);
    if (d.on && cbs) {
        std::vector<CbState *> gone;
        {
            std::unique_lock<std::shared_mutex> l(g_mx);
            for (uint32_t i = 0; i < count; ++i) {
                auto it = cbs[i] ? g_cbs.find(cbs[i]) : g_cbs.end();
                if (it == g_cbs.end()) continue;
                gone.push_back(it->second);
                g_cbs.erase(it);
            }
            g_epoch.fetch_add(1, std::memory_order_release);
        }
        retire(d, gone);
    }
    d.t.FreeCommandBuffers(device, pool, count, cbs);
}
VKAPI_ATTR void VKAPI_CALL DestroyCommandPool(VkDevice device, VkCommandPool pool, const VkAllocationCallbacks *alloc) {
    DeviceData &d = *deviceOf(device);
    if (d.on && pool) {
        auto gone = removeStates([&](const CbState &s) { return s.dev == &d && s.pool == pool; });
        retire(d, gone);
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.poolFamily.erase(pool);
    }
    d.t.DestroyCommandPool(device, pool, alloc);
}
VKAPI_ATTR VkResult VKAPI_CALL ResetCommandPool(VkDevice device, VkCommandPool pool, VkCommandPoolResetFlags flags) {
    DeviceData &d = *deviceOf(device);
    if (d.on) {
        // Every command buffer of the pool is back in the initial state, so none of them uses its query pool.
        std::vector<CbState *> mine;
        {
            std::shared_lock<std::shared_mutex> l(g_mx);
            for (auto &e : g_cbs)
                if (e.second->dev == &d && e.second->pool == pool) mine.push_back(e.second);
        }
        for (CbState *s : mine) {
            resetRecording(*s);
            if (flags & VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT) givePool(d, s->q);
        }
    }
    return d.t.ResetCommandPool(device, pool, flags);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo *info, const VkAllocationCallbacks *alloc, VkShaderModule *out) {
    DeviceData &d = *deviceOf(device);
    VkResult r = d.t.CreateShaderModule(device, info, alloc, out);
    if (r == VK_SUCCESS && d.prepared) {
        bool mayWrite = spirvMayWrite(info->pCode, info->codeSize / 4);
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.moduleMayWrite[*out] = mayWrite;
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyShaderModule(VkDevice device, VkShaderModule module, const VkAllocationCallbacks *alloc) {
    DeviceData &d = *deviceOf(device);
    if (d.prepared) {
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.moduleMayWrite.erase(module);
    }
    d.t.DestroyShaderModule(device, module, alloc);
}
VKAPI_ATTR VkResult VKAPI_CALL CreateRenderPass(VkDevice device, const VkRenderPassCreateInfo *info, const VkAllocationCallbacks *alloc, VkRenderPass *out) {
    DeviceData &d = *deviceOf(device);
    VkResult r = d.t.CreateRenderPass(device, info, alloc, out);
    if (r == VK_SUCCESS && d.on) {
        auto p = std::make_shared<const PassInfo>(passInfo(*info));
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.passes[*out] = std::move(p);
    }
    return r;
}
template <PFN_vkCreateRenderPass2 DeviceTable::*F>
VKAPI_ATTR VkResult VKAPI_CALL CreateRenderPass2T(VkDevice device, const VkRenderPassCreateInfo2 *info, const VkAllocationCallbacks *alloc, VkRenderPass *out) {
    DeviceData &d = *deviceOf(device);
    VkResult r = (d.t.*F)(device, info, alloc, out);
    if (r == VK_SUCCESS && d.on) {
        auto p = std::make_shared<const PassInfo>(passInfo(*info));
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.passes[*out] = std::move(p);
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyRenderPass(VkDevice device, VkRenderPass pass, const VkAllocationCallbacks *alloc) {
    DeviceData &d = *deviceOf(device);
    if (d.on) {
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.passes.erase(pass);
    }
    d.t.DestroyRenderPass(device, pass, alloc);
}

// Split mode needs the scissor of a pipeline it may cut to be dynamic. Where the application made
// it static, the pipeline is created with VK_DYNAMIC_STATE_SCISSOR added and the layer sets the
// pipeline's own scissor before each draw that uses it (syncScissor). A live device does this for
// every pipeline from the start, so that a K set later can cut draws of pipelines made before.
VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t count, const VkGraphicsPipelineCreateInfo *infos,
                                            const VkAllocationCallbacks *alloc, VkPipeline *out) {
    DeviceData &d = *deviceOf(device);
    if (!d.prepared) return d.t.CreateGraphicsPipelines(device, cache, count, infos, alloc, out);
    std::vector<PipeInfo> verdict(count);
    std::vector<VkGraphicsPipelineCreateInfo> copy;
    std::vector<VkPipelineDynamicStateCreateInfo> dyn(count);
    std::vector<std::vector<VkDynamicState>> states(count);
    {
        std::shared_lock<std::shared_mutex> l(d.mx);
        for (uint32_t i = 0; i < count; ++i) {
            const VkGraphicsPipelineCreateInfo &ci = infos[i];
            auto pass = d.passes.find(ci.renderPass);
            bool vsKnown = false, vsMayWrite = true;
            for (uint32_t k = 0; k < ci.stageCount; ++k)
                if (ci.pStages[k].stage == VK_SHADER_STAGE_VERTEX_BIT) {
                    auto m = d.moduleMayWrite.find(ci.pStages[k].module);
                    vsKnown = m != d.moduleMayWrite.end();
                    if (vsKnown) vsMayWrite = m->second;
                }
            verdict[i] = analyzePipeline(ci, pass == d.passes.end() ? nullptr : pass->second.get(), vsKnown, vsMayWrite);
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (!verdict[i].forced) continue;
        if (copy.empty()) copy.assign(infos, infos + count);
        const VkPipelineDynamicStateCreateInfo *old = infos[i].pDynamicState;
        if (old) {
            dyn[i] = *old;
            states[i].assign(old->pDynamicStates, old->pDynamicStates + old->dynamicStateCount);
        } else
            dyn[i] = VkPipelineDynamicStateCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        states[i].push_back(VK_DYNAMIC_STATE_SCISSOR);
        dyn[i].dynamicStateCount = uint32_t(states[i].size());
        dyn[i].pDynamicStates = states[i].data();
        copy[i].pDynamicState = &dyn[i];
    }
    VkResult r = d.t.CreateGraphicsPipelines(device, cache, count, copy.empty() ? infos : copy.data(), alloc, out);
    std::unique_lock<std::shared_mutex> l(d.mx);
    for (uint32_t i = 0; i < count; ++i)
        if (out[i]) d.pipelines[out[i]] = verdict[i];
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks *alloc) {
    DeviceData &d = *deviceOf(device);
    if (d.prepared) {
        std::unique_lock<std::shared_mutex> l(d.mx);
        d.pipelines.erase(pipeline);
    }
    d.t.DestroyPipeline(device, pipeline, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence) {
    DeviceData &d = *deviceOf(queue);
    uint64_t n = d.totals.submits.fetch_add(1, std::memory_order_relaxed) + 1;
    if (d.live) pollLive(d);
    if (d.cfg.log && n % kLogEvery == 0 && d.totals.presents.load(std::memory_order_relaxed) == 0) summary(d, "running");
    return d.t.QueueSubmit(queue, count, submits, fence);
}
VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *info) {
    DeviceData &d = *deviceOf(queue);
    uint64_t n = d.totals.presents.fetch_add(1, std::memory_order_relaxed) + 1;
    if (d.live) pollLive(d);
    if (d.cfg.log && n % kLogEvery == 0) summary(d, "running");
    return d.t.QueuePresentKHR(queue, info);
}

#ifdef GOYIELD_HAL
void known(DeviceData &d, VkQueue queue) {
    if (!queue) return;
    std::unique_lock<std::shared_mutex> l(g_mx);
    g_devices[keyOf(queue)] = &d;
}
VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue *queue) {
    DeviceData &d = *deviceOf(device);
    d.t.GetDeviceQueue(device, family, index, queue);
    known(d, *queue);
}
VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice device, const VkDeviceQueueInfo2 *info, VkQueue *queue) {
    DeviceData &d = *deviceOf(device);
    d.t.GetDeviceQueue2(device, info, queue);
    known(d, *queue);
}
// Android's loader owns the swapchain; what the driver sees of a present is the image coming back.
VKAPI_ATTR VkResult VKAPI_CALL QueueSignalReleaseImageANDROID(VkQueue queue, uint32_t count, const VkSemaphore *semaphores, VkImage image, int *fence) {
    DeviceData &d = *deviceOf(queue);
    uint64_t n = d.totals.presents.fetch_add(1, std::memory_order_relaxed) + 1;
    if (d.live) pollLive(d);
    if (d.cfg.log && n % kLogEvery == 0) summary(d, "running");
    return d.t.QueueSignalReleaseImageANDROID(queue, count, semaphores, image, fence);
}
#endif

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice device, const VkAllocationCallbacks *alloc) {
    if (!device) return;
    DeviceData *d = nullptr;
    {
        std::unique_lock<std::shared_mutex> l(g_mx);
        auto it = g_devices.find(keyOf(device));
        if (it == g_devices.end()) return;
        d = it->second;
        for (it = g_devices.begin(); it != g_devices.end();) it = it->second == d ? g_devices.erase(it) : std::next(it);   // its queues too
        g_epoch.fetch_add(1, std::memory_order_release);
    }
    auto gone = removeStates([&](const CbState &s) { return s.dev == d; });
    retire(*d, gone);
    for (QPool &p : d->idlePools) d->t.DestroyQueryPool(device, p.pool, nullptr);
    d->idlePools.clear();
    if (d->cfg.log) summary(*d, "device destroyed");
    d->t.DestroyDevice(device, alloc);
    delete d;
}

// ---------------------------------------------------------------------------------------------
// Names

enum Need : uint8_t { ALWAYS, ACTIVE, SPLIT };   // when a device function has to pass through the layer (SPLIT: K set at vkCreateDevice, or live)
struct Hook {
    const char *name;
    PFN_vkVoidFunction fn;
    Need need;
};
#define HOOK(name, fn, need) {"vk" #name, reinterpret_cast<PFN_vkVoidFunction>(fn), need}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char *name);
const Hook kDeviceHooks[] = {
    HOOK(GetDeviceProcAddr, GetDeviceProcAddr, ALWAYS),
    HOOK(DestroyDevice, DestroyDevice, ALWAYS),
    HOOK(CmdDraw, CmdDraw, ACTIVE),
    HOOK(CmdDrawIndexed, CmdDrawIndexed, ACTIVE),
    HOOK(CmdDrawIndirect, CmdDrawIndirectT<&DeviceTable::CmdDrawIndirect>, ACTIVE),
    HOOK(CmdDrawIndexedIndirect, CmdDrawIndirectT<&DeviceTable::CmdDrawIndexedIndirect>, ACTIVE),
    HOOK(CmdDrawIndirectCount, CmdDrawIndirectCountT<&DeviceTable::CmdDrawIndirectCount>, ACTIVE),
    HOOK(CmdDrawIndexedIndirectCount, CmdDrawIndirectCountT<&DeviceTable::CmdDrawIndexedIndirectCount>, ACTIVE),
    HOOK(CmdDrawIndirectCountKHR, CmdDrawIndirectCountT<&DeviceTable::CmdDrawIndirectCountKHR>, ACTIVE),
    HOOK(CmdDrawIndexedIndirectCountKHR, CmdDrawIndirectCountT<&DeviceTable::CmdDrawIndexedIndirectCountKHR>, ACTIVE),
    HOOK(CmdBeginRenderPass, CmdBeginRenderPass, ACTIVE),
    HOOK(CmdBeginRenderPass2, CmdBeginRenderPass2T<&DeviceTable::CmdBeginRenderPass2>, ACTIVE),
    HOOK(CmdBeginRenderPass2KHR, CmdBeginRenderPass2T<&DeviceTable::CmdBeginRenderPass2KHR>, ACTIVE),
    HOOK(CmdNextSubpass, CmdNextSubpass, ACTIVE),
    HOOK(CmdNextSubpass2, CmdNextSubpass2T<&DeviceTable::CmdNextSubpass2>, ACTIVE),
    HOOK(CmdNextSubpass2KHR, CmdNextSubpass2T<&DeviceTable::CmdNextSubpass2KHR>, ACTIVE),
    HOOK(CmdEndRenderPass, CmdEndRenderPass, ACTIVE),
    HOOK(CmdEndRenderPass2, CmdEndRenderPass2T<&DeviceTable::CmdEndRenderPass2>, ACTIVE),
    HOOK(CmdEndRenderPass2KHR, CmdEndRenderPass2T<&DeviceTable::CmdEndRenderPass2KHR>, ACTIVE),
    HOOK(BeginCommandBuffer, BeginCommandBuffer, ACTIVE),
    HOOK(EndCommandBuffer, EndCommandBuffer, ACTIVE),
    HOOK(CreateCommandPool, CreateCommandPool, ACTIVE),
    HOOK(DestroyCommandPool, DestroyCommandPool, ACTIVE),
    HOOK(ResetCommandPool, ResetCommandPool, ACTIVE),
    HOOK(AllocateCommandBuffers, AllocateCommandBuffers, ACTIVE),
    HOOK(FreeCommandBuffers, FreeCommandBuffers, ACTIVE),
    HOOK(CreateRenderPass, CreateRenderPass, ACTIVE),
    HOOK(CreateRenderPass2, CreateRenderPass2T<&DeviceTable::CreateRenderPass2>, ACTIVE),
    HOOK(CreateRenderPass2KHR, CreateRenderPass2T<&DeviceTable::CreateRenderPass2KHR>, ACTIVE),
    HOOK(DestroyRenderPass, DestroyRenderPass, ACTIVE),
    HOOK(QueueSubmit, QueueSubmit, ACTIVE),
    HOOK(QueuePresentKHR, QueuePresentKHR, ACTIVE),
#ifdef GOYIELD_HAL
    HOOK(GetDeviceQueue, GetDeviceQueue, ACTIVE),
    HOOK(GetDeviceQueue2, GetDeviceQueue2, ACTIVE),
    HOOK(QueueSignalReleaseImageANDROID, QueueSignalReleaseImageANDROID, ACTIVE),
#endif
    HOOK(CmdSetScissor, CmdSetScissor, SPLIT),
    HOOK(CmdBindPipeline, CmdBindPipeline, SPLIT),
    HOOK(CmdBeginQuery, CmdBeginQuery, SPLIT),
    HOOK(CmdEndQuery, CmdEndQuery, SPLIT),
    HOOK(CmdExecuteCommands, CmdExecuteCommands, SPLIT),
    HOOK(CreateShaderModule, CreateShaderModule, SPLIT),
    HOOK(DestroyShaderModule, DestroyShaderModule, SPLIT),
    HOOK(CreateGraphicsPipelines, CreateGraphicsPipelines, SPLIT),
    HOOK(DestroyPipeline, DestroyPipeline, SPLIT),
};
const Hook *deviceHook(const char *name) {
    for (const Hook &h : kDeviceHooks)
        if (!strcmp(h.name, name)) return &h;
    return nullptr;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char *name) {
    DeviceData *d = device ? deviceOf(device) : nullptr;
    if (!d || !name) return nullptr;
    const Hook *h = deviceHook(name);
    if (h && h->need == ALWAYS) return h->fn;
    PFN_vkVoidFunction below = d->next(device, name);
    if (!h || !below) return below;   // never offer a function the driver does not have
    bool wanted = h->need == ACTIVE ? d->on : d->prepared;
    return wanted ? h->fn : below;    // switched off: the application calls the next layer directly
}

// ---------------------------------------------------------------------------------------------
// Instance functions

const VkLayerProperties kLayer = {LAYER_NAME, VK_MAKE_VERSION(1, 1, 0), 1, "Adds GPU idle waits so the compositor can preempt (Adreno 530)"};

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceLayerProperties(uint32_t *count, VkLayerProperties *props) {
    if (!props) {
        *count = 1;
        return VK_SUCCESS;
    }
    if (*count < 1) return VK_INCOMPLETE;
    props[0] = kLayer;
    *count = 1;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *) {
    if (!layer || strcmp(layer, LAYER_NAME)) return VK_ERROR_LAYER_NOT_PRESENT;
    *count = 0;   // the layer adds no extension
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceLayerProperties(VkPhysicalDevice, uint32_t *count, VkLayerProperties *props) {
    return EnumerateInstanceLayerProperties(count, props);
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice gpu, const char *layer, uint32_t *count, VkExtensionProperties *props) {
    if (layer && !strcmp(layer, LAYER_NAME)) {
        *count = 0;
        return VK_SUCCESS;
    }
    InstanceData *inst = gpu ? instanceOf(gpu) : nullptr;
    if (!inst || !inst->t.EnumerateDeviceExtensionProperties) return VK_ERROR_LAYER_NOT_PRESENT;
    return inst->t.EnumerateDeviceExtensionProperties(gpu, layer, count, props);
}

template <class Info, class Link> Info *linkInfo(const void *chain, VkStructureType type) {
    for (auto *p = static_cast<const VkBaseInStructure *>(chain); p; p = p->pNext) {
        auto *info = reinterpret_cast<const Info *>(p);
        if (p->sType == type && info->function == VK_LAYER_LINK_INFO) return const_cast<Info *>(info);
    }
    return nullptr;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *info, const VkAllocationCallbacks *alloc, VkInstance *out) {
    auto *link = linkInfo<VkLayerInstanceCreateInfo, VkLayerInstanceLink>(info->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr next = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(next(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!create) return VK_ERROR_INITIALIZATION_FAILED;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;   // the next layer reads its own link
    VkResult r = create(info, alloc, out);
    if (r != VK_SUCCESS) return r;
    auto *d = new InstanceData;
    d->instance = *out;
    d->next = next;
#define X(n) d->t.n = reinterpret_cast<PFN_vk##n>(next(*out, "vk" #n));
    INSTANCE_FUNCS(X)
#undef X
    std::unique_lock<std::shared_mutex> l(g_mx);
    g_instances[keyOf(*out)] = d;
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance instance, const VkAllocationCallbacks *alloc) {
    if (!instance) return;
    InstanceData *d = nullptr;
    {
        std::unique_lock<std::shared_mutex> l(g_mx);
        auto it = g_instances.find(keyOf(instance));
        if (it == g_instances.end()) return;
        d = it->second;
        for (it = g_instances.begin(); it != g_instances.end();) it = it->second == d ? g_instances.erase(it) : std::next(it);   // its physical devices too
    }
    d->t.DestroyInstance(instance, alloc);
    delete d;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *info, const VkAllocationCallbacks *alloc, VkDevice *out) {
    auto *link = linkInfo<VkLayerDeviceCreateInfo, VkLayerDeviceLink>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    InstanceData *inst = instanceOf(gpu);
    PFN_vkGetInstanceProcAddr nextInstance = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr next = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto create = reinterpret_cast<PFN_vkCreateDevice>(nextInstance(inst ? inst->instance : VK_NULL_HANDLE, "vkCreateDevice"));
    if (!create) return VK_ERROR_INITIALIZATION_FAILED;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    VkResult r = create(gpu, info, alloc, out);
    if (r != VK_SUCCESS) return r;

    auto *d = new DeviceData;
    d->device = *out;
    d->next = next;
#define X(n) d->t.n = reinterpret_cast<PFN_vk##n>(next(*out, "vk" #n));
    DEVICE_FUNCS(X)
#undef X
    d->t.QueueSignalReleaseImageANDROID = reinterpret_cast<PFN_ReleaseImage>(next(*out, "vkQueueSignalReleaseImageANDROID"));
    const Identity &who = identity(true);   // read again: this is the name the per-process switch tests and the log shows
    // The control file is read here, once, and its text kept for the controls below.
    d->conf = confPath();
    d->confShown = shownPath(d->conf);
    FileControls text;
    const FileControls *file = nullptr;
    if (!d->conf.empty()) {
        char bad[200] = "";
        switch (readConf(d->conf.c_str(), &text, bad, sizeof bad)) {
        case CONF_OK: file = &text; d->confSeen = true; break;
        case CONF_BAD: say("control file %s ignored: %s", d->confShown.c_str(), bad); d->confRefused = true; break;
        case CONF_ABSENT: break;
        }
    }
    Source from[K_COUNT] = {};
    const uint32_t every = control(K_EVERY, file, &from[K_EVERY]), split = control(K_SPLIT, file, &from[K_SPLIT]);
    d->cfg = makeConfig(every, split, control(K_LOG, file, &from[K_LOG]), control(K_BUDGET, file, &from[K_BUDGET]));
    const bool live = control(K_LIVE, file, &from[K_LIVE]) != 0;
    const Config asked = d->cfg;
    char only[128], never[128], why[400] = "";
    const char *off = nullptr;
    if (!d->cfg.active() && !live) off = "controls off";
    else {
        from[K_PROC] = controlText(K_PROC, file, only);
        from[K_NOTPROC] = controlText(K_NOTPROC, file, never);
        const struct {
            const char *name;
            bool have;
        } needed[] = {{"vkCreateQueryPool", d->t.CreateQueryPool != nullptr}, {"vkDestroyQueryPool", d->t.DestroyQueryPool != nullptr},
                      {"vkCmdResetQueryPool", d->t.CmdResetQueryPool != nullptr}, {"vkCmdWriteTimestamp", d->t.CmdWriteTimestamp != nullptr},
                      {"vkCmdSetScissor", d->t.CmdSetScissor != nullptr}};
        switch (processVerdict(who.name, only, never)) {
        case P_ALLOWED: break;
        case P_NOT_NAMED: snprintf(why, sizeof why, "process filter: the process name does not contain debug.go.yield.proc \"%s\"", only); break;
        case P_EXCLUDED: snprintf(why, sizeof why, "process filter: the process name contains debug.go.yield.notproc \"%s\"", never); break;
        case P_NAME_UNKNOWN: snprintf(why, sizeof why, "process filter: the process name could not be read"); break;
        }
        for (auto &f : needed)
            if (!why[0] && !f.have) snprintf(why, sizeof why, "the driver lacks %s", f.name);
        if (why[0]) off = why;
        else if (!inst || !inst->t.GetPhysicalDeviceQueueFamilyProperties)
            off = "the instance of this device is not known";
        else {
            uint32_t n = 0;
            inst->t.GetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
            std::vector<VkQueueFamilyProperties> q(n);
            inst->t.GetPhysicalDeviceQueueFamilyProperties(gpu, &n, q.data());
            bool any = false;
            for (uint32_t i = 0; i < n; ++i) {
                d->familyHasTimestamps.push_back(q[i].timestampValidBits != 0);
                any = any || q[i].timestampValidBits != 0;
            }
            if (!any) off = "no queue family has timestamps";
        }
    }
    const uint64_t now = monotonicNs();
    if (off) {   // exactly as with the controls off: the application gets the next layer's device functions
        d->cfg = Config{};
        d->cfg.log = asked.log;
    } else {
        d->on = true;
        d->live = live;
        d->prepared = live || d->cfg.splitting();
        if (live) {
            // The interval comes from the environment only: it exists for tests off the headset.
            d->liveIntervalNs = uint64_t(liveIntervalMs(parseControl(getenv("GO_YIELD_LIVE_MS"), kMaxLiveIntervalMs))) * 1000000ull;
            d->livePoll.last.store(now, std::memory_order_relaxed);
        }
    }
    d->values.store(packValues(d->cfg), std::memory_order_relaxed);
    // One line per device, whatever the log control says: it shows which processes loaded the layer and what it does there.
    // When the control file gave a control the line ends with where each one came from.
    char sources[700];   // at most three lists of seven keys and a path of kShownPathMax characters
    describeSources(from, d->confShown.c_str(), sources, sizeof sources);
    if (!off)
        say("device created: active, every=%u split=%u budget=%u live=%u t=%llu%s", d->cfg.every, d->cfg.split, d->cfg.budget, live ? 1u : 0u,
            (unsigned long long)now, sources);
    else if (asked.active() || live)
        say("device created: inactive (%s), every=%u split=%u%s were asked for%s", off, asked.every, asked.split, live ? " live=1" : "", sources);
    else say("device created: inactive (%s)%s", off, sources);
    std::unique_lock<std::shared_mutex> l(g_mx);
    g_devices[keyOf(*out)] = d;
    g_epoch.fetch_add(1, std::memory_order_release);
    return r;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char *name);
const Hook kInstanceHooks[] = {
    HOOK(GetInstanceProcAddr, GetInstanceProcAddr, ALWAYS),
    HOOK(CreateInstance, CreateInstance, ALWAYS),
    HOOK(DestroyInstance, DestroyInstance, ALWAYS),
    HOOK(CreateDevice, CreateDevice, ALWAYS),
    HOOK(EnumerateInstanceLayerProperties, EnumerateInstanceLayerProperties, ALWAYS),
    HOOK(EnumerateInstanceExtensionProperties, EnumerateInstanceExtensionProperties, ALWAYS),
    HOOK(EnumerateDeviceLayerProperties, EnumerateDeviceLayerProperties, ALWAYS),
    HOOK(EnumerateDeviceExtensionProperties, EnumerateDeviceExtensionProperties, ALWAYS),
};
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char *name) {
    if (!name) return nullptr;
    for (const Hook &h : kInstanceHooks)
        if (!strcmp(h.name, name)) return h.fn;
    InstanceData *inst = nullptr;
    if (instance) {
        std::shared_lock<std::shared_mutex> l(g_mx);
        auto it = g_instances.find(keyOf(instance));
        if (it != g_instances.end()) inst = it->second;
    }
    if (!inst) return nullptr;
    PFN_vkVoidFunction below = inst->next(instance, name);
    const Hook *h = deviceHook(name);
#ifdef GOYIELD_HAL
    // Below the loader a command buffer does not lead to its device, and the loader takes device functions from vkGetDeviceProcAddr.
    return h && below && h->need == ALWAYS ? h->fn : below;
#else
    // A device function asked for through the instance: the layer's own, which finds the device at each call.
    return h && below ? h->fn : below;
#endif
}

}   // namespace

#ifdef GOYIELD_HAL
// ---------------------------------------------------------------------------------------------
// The same code as a driver module (hardware/hwvulkan.h) that wraps the real one, so that every
// process that uses Vulkan gets it, with no layer to find. Android's loader opens
// /vendor/lib64/hw/vulkan.<ro.hardware.vulkan>.so; this module opens the module it stands in
// front of (GOYIELD_NEXT_HAL at build time, the environment variable GO_YIELD_NEXT_HAL for tests)
// and answers its three entry points. The driver's objects go back to the loader untouched.
#include <dlfcn.h>
#include <cerrno>
#include <cstddef>
#ifndef GOYIELD_NEXT_HAL
#ifdef __LP64__
#define GOYIELD_NEXT_HAL "/vendor/lib64/hw/vulkan.goyield-next.so"
#else
#define GOYIELD_NEXT_HAL "/vendor/lib/hw/vulkan.goyield-next.so"
#endif
#endif

namespace {
// hw_module_t, hw_device_t and hwvulkan_device_t of hardware/hardware.h and hardware/hwvulkan.h, which the
// NDK does not ship. The reserved words are 64 bits wide on LP64 and 32 bits wide otherwise.
#ifdef __LP64__
typedef uint64_t HwReserved;
#else
typedef uint32_t HwReserved;
#endif
struct HwModule;
struct HwDevice;
struct HwMethods {
    int (*open)(const HwModule *, const char *, HwDevice **);
};
struct HwModule {
    uint32_t tag;
    uint16_t moduleApi, halApi;
    const char *id, *name, *author;
    HwMethods *methods;
    void *dso;
    HwReserved reserved[25];
};
struct HwDevice {
    uint32_t tag, version;
    HwModule *module;
    HwReserved reserved[12];
    int (*close)(HwDevice *);
    PFN_vkEnumerateInstanceExtensionProperties enumerate;
    PFN_vkCreateInstance create;
    PFN_vkGetInstanceProcAddr proc;
};
#ifdef __LP64__
static_assert(sizeof(HwModule) == 248 && offsetof(HwDevice, enumerate) == 120, "hwvulkan layout");
#else
static_assert(sizeof(HwModule) == 128 && offsetof(HwDevice, enumerate) == 64, "hwvulkan layout");
#endif

HwDevice *g_real;
HwDevice g_wrapped;

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL realProc(VkInstance instance, const char *name) {
    if (!strcmp(name, "vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(g_real->create);
    return g_real->proc(instance, name);
}
VKAPI_ATTR VkResult VKAPI_CALL HalCreateInstance(const VkInstanceCreateInfo *info, const VkAllocationCallbacks *alloc, VkInstance *out) {
    VkLayerInstanceLink link{nullptr, realProc, nullptr};
    VkLayerInstanceCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO;
    li.pNext = info->pNext;
    li.function = VK_LAYER_LINK_INFO;
    li.u.pLayerInfo = &link;
    VkInstanceCreateInfo mine = *info;
    mine.pNext = &li;
    return CreateInstance(&mine, alloc, out);
}
VKAPI_ATTR VkResult VKAPI_CALL HalEnumeratePhysicalDevices(VkInstance instance, uint32_t *count, VkPhysicalDevice *gpus) {
    InstanceData *inst = instanceOf(instance);
    if (!inst || !inst->t.EnumeratePhysicalDevices) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = inst->t.EnumeratePhysicalDevices(instance, count, gpus);
    if (gpus && (r == VK_SUCCESS || r == VK_INCOMPLETE)) {
        std::unique_lock<std::shared_mutex> l(g_mx);
        for (uint32_t i = 0; i < *count; ++i) g_instances[keyOf(gpus[i])] = inst;
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL HalCreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *info, const VkAllocationCallbacks *alloc, VkDevice *out) {
    InstanceData *inst = instanceOf(gpu);
    if (!inst) return VK_ERROR_INITIALIZATION_FAILED;
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(g_real->proc(inst->instance, "vkGetDeviceProcAddr"));
    if (!gdpa) return VK_ERROR_INITIALIZATION_FAILED;
    VkLayerDeviceLink link{nullptr, realProc, gdpa};
    VkLayerDeviceCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO;
    li.pNext = info->pNext;
    li.function = VK_LAYER_LINK_INFO;
    li.u.pLayerInfo = &link;
    VkDeviceCreateInfo mine = *info;
    mine.pNext = &li;
    return CreateDevice(gpu, &mine, alloc, out);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL HalProc(VkInstance instance, const char *name) {
    if (!name) return nullptr;
    const struct {
        const char *name;
        PFN_vkVoidFunction fn;
    } own[] = {
        {"vkGetInstanceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(HalProc)},
        {"vkCreateInstance", reinterpret_cast<PFN_vkVoidFunction>(HalCreateInstance)},
        {"vkCreateDevice", reinterpret_cast<PFN_vkVoidFunction>(HalCreateDevice)},
        {"vkEnumeratePhysicalDevices", reinterpret_cast<PFN_vkVoidFunction>(HalEnumeratePhysicalDevices)},
        {"vkDestroyInstance", reinterpret_cast<PFN_vkVoidFunction>(DestroyInstance)},
    };
    for (auto &o : own)
        if (!strcmp(o.name, name)) return o.fn;
    // A driver has no layers to list, and its extension lists are the real driver's.
    if (!strncmp(name, "vkEnumerate", 11)) return g_real->proc(instance, name);
    if (!instance) return g_real->proc(instance, name);
    return GetInstanceProcAddr(instance, name);
}
int halClose(HwDevice *) { return g_real ? g_real->close(g_real) : 0; }
int halOpen(const HwModule *module, const char *id, HwDevice **out) {
    static void *lib;
    if (!lib) {
        const char *path = getenv("GO_YIELD_NEXT_HAL");
        if (!path || !*path) path = GOYIELD_NEXT_HAL;
        lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            say("cannot open the driver module %s: %s", path, dlerror());
            return -ENOENT;
        }
    }
    auto *real = static_cast<HwModule *>(dlsym(lib, "HMI"));
    if (!real || real == module || real->tag != module->tag || strcmp(real->id, "vulkan")) return -EINVAL;
    real->dso = lib;
    int err = real->methods->open(real, id, &g_real);
    if (err) return err;
    g_wrapped = *g_real;
    g_wrapped.create = HalCreateInstance;
    g_wrapped.proc = HalProc;
    g_wrapped.close = halClose;
    *out = &g_wrapped;
    return 0;
}
HwMethods g_methods{halOpen};
}   // namespace
extern "C" {
__attribute__((visibility("default"))) HwModule HMI{0x48574d54, 1, 0x100, "vulkan", "Pacific yield wrapper", "Pacific", &g_methods, nullptr, {}};
}

#else
// ---------------------------------------------------------------------------------------------
// What the loader looks up. Android's loader opens libVkLayer_*.so from the application's library
// directory or /data/local/debug/vulkan and looks for these names; the desktop loader reads the
// manifest and calls vkNegotiateLoaderLayerInterfaceVersion.

EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *name) { return GetInstanceProcAddr(instance, name); }
EXPORT PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char *name) { return GetDeviceProcAddr(device, name); }
EXPORT VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *count, VkLayerProperties *props) {
    return EnumerateInstanceLayerProperties(count, props);
}
EXPORT VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *layer, uint32_t *count, VkExtensionProperties *props) {
    return EnumerateInstanceExtensionProperties(layer, count, props);
}
EXPORT VkResult VKAPI_CALL vkEnumerateDeviceLayerProperties(VkPhysicalDevice gpu, uint32_t *count, VkLayerProperties *props) {
    return EnumerateDeviceLayerProperties(gpu, count, props);
}
EXPORT VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(VkPhysicalDevice gpu, const char *layer, uint32_t *count, VkExtensionProperties *props) {
    return EnumerateDeviceExtensionProperties(gpu, layer, count, props);
}
EXPORT VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (!v || v->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) return VK_ERROR_INITIALIZATION_FAILED;
    if (v->loaderLayerInterfaceVersion > 2) v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = GetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}
#endif   // GOYIELD_HAL
