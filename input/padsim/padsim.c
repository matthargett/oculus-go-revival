// Lab only. Plays simulated game controllers on a headset that has none,
// so that the kernel drivers, Android and the browser can be exercised.
// It owns no device node: the loader opens a pool of uhid and uinput
// descriptors as root, and this program inherits them, drops to the shell
// user and never opens anything privileged itself.
#define _GNU_SOURCE
#include "padsim.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <linux/uhid.h>

enum { SHELL_UID = 2000, UHID_POOL = 4, UINPUT_POOL = 3, LOG_CAP = 256 * 1024 };

// pad-nodes may see a destroy and a create inside one of its polls if they
// are closer than this, and the kernel may then reuse the event number.
#define SETTLE_US 200000ull
#define MODE_POLL_US 50000ull
// How far into a phase the wire values are written to the log.
#define SAMPLE_US 250000ull
// A pad that is this far behind its schedule says so once in the log.
#define LATE_US 100000ull

struct out out;

struct slot {
    const struct device *device;
    enum timeline timeline;
    unsigned options, hz;
    int uhid, uinput[2];
    bool connected, failed, deferred;
    bool closing; // the kernel is still removing the device
    bool late;
    const struct layout *layout; // the report in use
    uint8_t report[REPORT_MAX];
    uint64_t step, phase_start;
    uint32_t seq;
    enum phase phase;
    int press;
    bool sampled, system_down;
    struct evstate ev;
};

static struct slot slots[SLOTS];
static unsigned slot_count;
static int uhid_pool[UHID_POOL], uinput_pool[UINPUT_POOL];
static unsigned uhid_count, uinput_count;
static uint64_t last_destroy; // when the kernel finished the last removal
static bool any_destroy;
static uint64_t clock_now;    // what the current action counts as "now"

// Removing a device blocks until the kernel has taken its nodes away:
// 50 to 270 ms on the 4.4 kernel under qemu (qemu/README.md). A helper
// thread makes that call, so that the other pads keep their pace. It gets
// copies of what it needs and touches nothing else of the program.
struct removal {
    pthread_t thread;
    bool threaded;
    atomic_int done;
    int result;
    unsigned index;
    const struct device *device;
    int uhid, uinput[2];
    uint64_t started;
};
static struct removal removals[SLOTS];
static unsigned removing;
static int wake_pipe[2] = {-1, -1};
// With --test-descriptors: how long a removal takes, since a socket pair
// has no kernel driver behind it to take that time.
static unsigned test_removal_ms;

static volatile sig_atomic_t stop_signal;
static sigset_t loop_signals;

static const char *directory = "/data/local/tmp/apptest";
static int log_fd = -1;
static size_t log_bytes;
static bool log_full;

// Feature requests that --dump pretends the kernel made after a connect.
static int dump_gets[8];
static unsigned dump_get_count;

static uint64_t mode_read, epoch;

static uint64_t monotonic(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000 + (uint64_t)now.tv_nsec / 1000;
}

void log_line(int slot, const char *device, const char *format, ...) {
    char line[1024];
    va_list arguments;
    int at = slot < 0 ? snprintf(line, sizeof line, "%lld - - ", (long long)out.ms)
                      : snprintf(line, sizeof line, "%lld %d %s ", (long long)out.ms, slot, device);
    va_start(arguments, format);
    vsnprintf(line + at, sizeof line - (size_t)at - 1, format, arguments);
    va_end(arguments);
    size_t size = strlen(line);
    line[size++] = '\n';
    if (out.dump) {
        fputs("L ", stdout);
        fwrite(line, 1, size, stdout);
        return;
    }
    if (log_fd < 0 || log_full) return;
    // The operator reads this file over adb, and a looping timeline never
    // ends, so it stops at a fixed size and says so.
    if (log_bytes + size > LOG_CAP - 40) {
        size = (size_t)snprintf(line, sizeof line, "%lld - - log-full\n", (long long)out.ms);
        log_full = true;
    }
    if (write(log_fd, line, size) == (ssize_t)size) log_bytes += size;
}

int out_write(unsigned slot, const char *channel, int fd, const void *data, size_t size) {
    if (out.dump) {
        const uint8_t *bytes = data;
        printf("W %lld %u %s ", (long long)out.ms, slot, channel);
        for (size_t i = 0; i < size; i++) printf("%02x", bytes[i]);
        putchar('\n');
        return 0;
    }
    ssize_t wrote;
    do wrote = write(fd, data, size);
    while (wrote < 0 && errno == EINTR);
    if (wrote < 0) return -errno;
    return (size_t)wrote == size ? 0 : -EIO;
}

int out_ioctl(unsigned slot, const char *channel, int fd, unsigned long request,
              const char *name, unsigned long value, const char *text) {
    if (out.dump) {
        printf("I %lld %u %s %s ", (long long)out.ms, slot, channel, name);
        if (text) printf("%s\n", text);
        else printf("%lu\n", value);
        return 0;
    }
    if (out.test) return 0;
    return ioctl(fd, request, value) < 0 ? -errno : 0;
}

static void stamp(void) {
    clock_now = monotonic();
    out.ms = (int64_t)((clock_now - mode_read) / 1000);
}

static void fail(unsigned index, const char *what, int error) {
    struct slot *slot = &slots[index];
    log_line((int)index, slot->device->name, "error %s=%d", what, -error);
    slot->failed = true;
}

static void switch_report(unsigned index, int asked) {
    struct slot *slot = &slots[index];
    const struct device *device = slot->device;
    if (asked < 0 || !device->full || slot->layout == device->full) return;
    if (asked != device->wake[0] && asked != device->wake[1]) return;
    slot->layout = device->full;
    log_line((int)index, device->name, "switch report=%s size=%u after=0x%02x", device->full->name,
             device->full->size, (unsigned)asked);
}

static void connect_slot(unsigned index) {
    struct slot *slot = &slots[index];
    const struct device *device = slot->device;
    bool realname = slot->options & OPT_REALNAME;
    // What the kernel said about the device this descriptor carried
    // under an earlier mode is not about this one.
    if (!out.dump && device->route == ROUTE_UHID) {
        static struct uhid_event stale;
        while (read(slot->uhid, &stale, sizeof stale) > 0) {}
    }
    int result = device->route == ROUTE_UHID
        ? uhid_create(index, slot->uhid, device, realname)
        : uinput_create(index, slot->uinput, device, realname, &slot->ev);
    if (result) {
        fail(index, "connect", result);
        return;
    }
    slot->connected = true;
    slot->layout = device->basic;
    slot->seq = 0;
    slot->phase = PH_OFF;
    slot->press = -1;
    slot->system_down = false;
    log_line((int)index, device->name, "connect id=%04x:%04x bus=%u version=0x%04x name=%s%s",
             device->vendor, device->product_id, device->bus, device->version, device->product,
             realname ? "" : " (sim)");
    for (unsigned i = 0; out.dump && device->route == ROUTE_UHID && i < dump_get_count; i++) {
        struct uhid_event event = {.type = UHID_GET_REPORT};
        event.u.get_report.id = i + 1;
        event.u.get_report.rnum = (uint8_t)dump_gets[i];
        event.u.get_report.rtype = UHID_FEATURE_REPORT;
        printf("R %lld %u uhid get-report 0x%02x\n", (long long)out.ms, index,
               (unsigned)dump_gets[i]);
        switch_report(index, uhid_handle(index, slot->uhid, device, &event, sizeof event));
    }
}

static void service(unsigned index);

static int remove_device(const struct removal *removal) {
    return removal->device->route == ROUTE_UHID
        ? uhid_destroy(removal->index, removal->uhid)
        : uinput_destroy(removal->index, removal->uinput, removal->device);
}

static void *removal_thread(void *argument) {
    struct removal *removal = argument;
    if (out.test && test_removal_ms) {
        struct timespec pause = {test_removal_ms / 1000, (long)(test_removal_ms % 1000) * 1000000};
        nanosleep(&pause, NULL);
    }
    removal->result = remove_device(removal);
    atomic_store(&removal->done, 1);
    // Only to end the loop's wait. A full pipe has done that already.
    if (write(wake_pipe[1], "", 1) < 0) {}
    return NULL;
}

// Closes the books on every removal the kernel has finished. What the
// kernel said while the device went (close, stop) is read here, so that
// it is logged under that device's name before anything reuses the slot.
static unsigned collect(void) {
    unsigned count = 0;
    for (unsigned i = 0; i < slot_count; i++) {
        struct slot *slot = &slots[i];
        struct removal *removal = &removals[i];
        if (!slot->closing || !atomic_load(&removal->done)) continue;
        if (removal->threaded) pthread_join(removal->thread, NULL);
        removal->threaded = false;
        if (!out.dump) {
            stamp();
            if (slot->device->route == ROUTE_UHID && !slot->failed) service(i);
        }
        slot->closing = false;
        removing--;
        // The gap before the next create counts from here, where the last
        // node is gone, and not from the request.
        last_destroy = clock_now;
        any_destroy = true;
        if (removal->result)
            log_line((int)i, slot->device->name, "error disconnect=%d", -removal->result);
        log_line((int)i, slot->device->name, "removed took=%u",
                 (unsigned)((clock_now - removal->started) / 1000));
        count++;
    }
    return count;
}

// Waits for every removal under way; says how many there were.
static unsigned finish_removals(void) {
    for (unsigned i = 0; i < slot_count; i++)
        if (slots[i].closing && removals[i].threaded) {
            pthread_join(removals[i].thread, NULL);
            removals[i].threaded = false;
        }
    return collect();
}

static void disconnect_slot(unsigned index) {
    struct slot *slot = &slots[index];
    struct removal *removal = &removals[index];
    if (!slot->connected) return;
    slot->connected = false;
    slot->closing = true;
    removing++;
    log_line((int)index, slot->device->name, "disconnect");
    removal->threaded = false;
    removal->result = 0;
    removal->index = index;
    removal->device = slot->device;
    removal->uhid = slot->uhid;
    removal->uinput[0] = slot->uinput[0];
    removal->uinput[1] = slot->uinput[1];
    removal->started = clock_now;
    atomic_store(&removal->done, 0);
    // A dump has no kernel to wait for. Without a thread the call is
    // made here, and the other pads wait as long as it takes.
    if (!out.dump && !pthread_create(&removal->thread, NULL, removal_thread, removal)) {
        removal->threaded = true;
        return;
    }
    removal->result = remove_device(removal);
    atomic_store(&removal->done, 1);
    collect();
}

static int32_t wire(const struct slot *slot, unsigned control) {
    const struct field *field = find_field(slot->layout, control);
    uint32_t raw = get_bits(slot->report, field->byte, field->bit, field->width);
    return field->width == 16 ? (int16_t)raw : (int32_t)raw;
}

static int32_t clone_axis(const struct slot *slot, unsigned source, bool *found) {
    const struct device *device = slot->device;
    for (unsigned n = 0; n < device->node_count; n++)
        for (unsigned i = 0; i < device->nodes[n].abs_count; i++)
            if (device->nodes[n].abs[i].source == source) {
                *found = true;
                return slot->ev.last[n][i];
            }
    *found = false;
    return 0;
}

// Touch and motion go out in parts of the reports that no generic driver
// decodes. One line per phase records what was sent, read back from the
// bytes and not from the timeline.
static void sample(unsigned index, const struct pad_state *state) {
    struct slot *slot = &slots[index];
    const struct device *device = slot->device;
    bool touch = slot->phase == PH_TOUCH1 || slot->phase == PH_TOUCH2;
    bool clone = device->route == ROUTE_UINPUT, found = false;
    if (touch) {
        if (clone) {
            int32_t x = clone_axis(slot, E_PAD0_X, &found);
            if (!found) {
                log_line((int)index, device->name, "touch unsent");
                return;
            }
            for (unsigned c = 0; c < 2; c++)
                if (state->touch[c].down) {
                    x = clone_axis(slot, c ? E_PAD1_X : E_PAD0_X, &found);
                    log_line((int)index, device->name, "touch %u x=%d y=%d", c + 1, x,
                             clone_axis(slot, c ? E_PAD1_Y : E_PAD0_Y, &found));
                }
            return;
        }
        if (!find_field(slot->layout, C_T0_X)) {
            log_line((int)index, device->name, "touch unsent report=%s", slot->layout->name);
            return;
        }
        for (unsigned c = 0; c < 2; c++)
            if (!wire(slot, c ? C_T1_UP : C_T0_UP))
                log_line((int)index, device->name, "touch %u id=%d x=%d y=%d", c + 1,
                         wire(slot, c ? C_T1_ID : C_T0_ID), wire(slot, c ? C_T1_X : C_T0_X),
                         wire(slot, c ? C_T1_Y : C_T0_Y));
        return;
    }
    int32_t values[6];
    if (clone) {
        for (unsigned i = 0; i < 6; i++) values[i] = clone_axis(slot, E_GX + i, &found);
    } else if (find_field(slot->layout, C_GX)) {
        for (unsigned i = 0; i < 6; i++) values[i] = wire(slot, C_GX + i);
        found = true;
    }
    if (!found) {
        // Rest has nothing to miss; a motion phase does.
        if (slot->phase != PH_IDLE)
            log_line((int)index, device->name, "motion unsent%s%s", clone ? "" : " report=",
                     clone ? "" : slot->layout->name);
        return;
    }
    log_line((int)index, device->name, "gyro x=%d y=%d z=%d", values[0], values[1], values[2]);
    log_line((int)index, device->name, "accel x=%d y=%d z=%d", values[3], values[4], values[5]);
}

static int send_state(unsigned index, const struct pad_state *state) {
    struct slot *slot = &slots[index];
    const struct device *device = slot->device;
    if (device->route == ROUTE_UINPUT)
        return uinput_send(index, slot->uinput, device, state, &slot->ev);
    pack_report(slot->layout, state, slot->report);
    int result = uhid_input(index, slot->uhid, slot->report, slot->layout->size);
    // A report that carries one button is sent when that button changes.
    bool down = state->buttons >> B_SYS & 1;
    if (!result && device->system && down != slot->system_down) {
        uint8_t report[REPORT_MAX];
        slot->system_down = down;
        pack_report(device->system, state, report);
        result = uhid_input(index, slot->uhid, report, device->system->size);
    }
    return result;
}

static bool can_send(const struct slot *slot, int button) {
    const struct device *device = slot->device;
    if (device->route == ROUTE_UINPUT) return true;
    return find_field(slot->layout, C_BTN + (unsigned)button) ||
           (device->system && find_field(device->system, C_BTN + (unsigned)button));
}

// One step of one pad's timeline.
static void play(unsigned index, uint64_t us) {
    struct slot *slot = &slots[index];
    const struct device *device = slot->device;
    struct moment moment;
    timeline_at(slot->timeline, device, slot->options, us, &moment);
    if (moment.phase == PH_OFF) {
        disconnect_slot(index);
        slot->phase = PH_OFF;
        return;
    }
    if (!slot->connected) {
        // Not while any device is on its way out either: its event
        // numbers are free only once the kernel is done with it.
        if (removing || (any_destroy && clock_now - last_destroy < SETTLE_US)) {
            if (!slot->deferred) log_line((int)index, device->name, "defer connect");
            slot->deferred = true;
            return;
        }
        slot->deferred = false;
        connect_slot(index);
        if (!slot->connected) return;
    }
    if (moment.phase != slot->phase) {
        slot->phase = moment.phase;
        slot->phase_start = us;
        slot->sampled = false;
        log_line((int)index, device->name, "mark %s", phase_names[moment.phase]);
    }
    if (moment.press != slot->press) {
        slot->press = moment.press;
        if (moment.press >= 0) {
            if (can_send(slot, moment.press))
                log_line((int)index, device->name, "press %s", button_names[moment.press]);
            else
                log_line((int)index, device->name, "press %s skipped=no-field report=%s",
                         button_names[moment.press], slot->layout->name);
        }
    }
    moment.state.seq = slot->seq++;
    int result = send_state(index, &moment.state);
    if (result) {
        fail(index, "write", result);
        return;
    }
    if (!slot->sampled && us - slot->phase_start >= SAMPLE_US &&
        (slot->phase == PH_IDLE || slot->phase >= PH_TOUCH1)) {
        slot->sampled = true;
        sample(index, &moment.state);
    }
}

static uint64_t step_time(const struct slot *slot) {
    return slot->step * 1000000 / slot->hz;
}

// Puts a parsed mode into the slots. Returns the reason it cannot be played.
static const char *assign(const struct pad_mode *mode) {
    unsigned uhid = 0, uinput = 0;
    for (unsigned i = 0; i < mode->count; i++) {
        const struct device *device = mode->pads[i].device;
        if (device->route == ROUTE_UHID) uhid++;
        else uinput += device->node_count;
    }
    if (!out.dump && (uhid > uhid_count || uinput > uinput_count)) return "pool";
    uhid = uinput = 0;
    memset(slots, 0, sizeof slots);
    for (unsigned i = 0; i < mode->count; i++) {
        struct slot *slot = &slots[i];
        slot->device = mode->pads[i].device;
        slot->timeline = mode->pads[i].timeline;
        slot->options = mode->pads[i].options;
        slot->hz = mode->pads[i].hz;
        slot->press = -1;
        slot->uhid = slot->uinput[0] = slot->uinput[1] = -1;
        if (out.dump) continue;
        if (slot->device->route == ROUTE_UHID) slot->uhid = uhid_pool[uhid++];
        else
            for (unsigned n = 0; n < slot->device->node_count; n++)
                slot->uinput[n] = uinput_pool[uinput++];
    }
    slot_count = mode->count;
    return NULL;
}

static void open_log(void) {
    char path[512];
    struct stat status;
    if (log_fd >= 0) close(log_fd);
    snprintf(path, sizeof path, "%s/pad-log", directory);
    // Non-blocking, because the shell user owns the directory: a FIFO
    // under this name would hold the open, and every pad with it, until
    // something read it. Only a regular file is written.
    log_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_NOFOLLOW | O_NONBLOCK |
                            O_NOCTTY | O_CLOEXEC, 0644);
    if (log_fd < 0) {
        fprintf(stderr, "padsim: %s: %s\n", path, strerror(errno));
    } else if (fstat(log_fd, &status) || !S_ISREG(status.st_mode)) {
        fprintf(stderr, "padsim: %s: not a regular file\n", path);
        close(log_fd);
        log_fd = -1;
    }
    log_bytes = 0;
    log_full = false;
}

// A new mode: everything that was connected goes, the log starts over, and
// the timelines start at zero once the settle time has passed.
static void apply(const char *line, size_t size, const char *reason) {
    struct pad_mode mode = {0};
    stamp();
    // All of them leave at once, each on its helper, and the new log
    // starts only when the kernel has removed the last one: whoever reads
    // the new `mode` line finds no node of the old mode, and the old
    // devices' last events are in the old log under their own names.
    for (unsigned i = 0; i < slot_count; i++) disconnect_slot(i);
    unsigned removed = finish_removals();
    slot_count = 0;
    open_log();
    clock_now = monotonic();
    mode_read = clock_now;
    // The whole gap then lies in the new log, as `settle=200`.
    if (removed) last_destroy = clock_now;
    out.ms = 0;
    if (!reason) reason = parse_mode(line, size, &mode);
    if (!reason) reason = assign(&mode);
    if (reason) {
        log_line(-1, NULL, "bad-mode reason=%s", reason);
        return;
    }
    uint64_t settle = 0;
    if (any_destroy && clock_now - last_destroy < SETTLE_US)
        settle = SETTLE_US - (clock_now - last_destroy);
    epoch = clock_now + settle;
    if (size && line[size - 1] == '\n') size--;
    log_line(-1, NULL, "mode settle=%u line=%.*s", (unsigned)(settle / 1000), (int)size, line);
}

enum { NEVER, MISSING, UNREADABLE, READ };
static struct {
    int state;
    dev_t device;
    ino_t inode;
    off_t size;
    struct timespec changed;
} seen;

static void poll_mode(void) {
    char path[512], line[256];
    struct stat status;
    snprintf(path, sizeof path, "%s/pad-mode", directory);
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &status) || !S_ISREG(status.st_mode)) {
        int state = fd < 0 && errno == ENOENT ? MISSING : UNREADABLE;
        if (fd >= 0) close(fd);
        if (seen.state == state) return;
        seen.state = state;
        apply(NULL, 0, state == MISSING ? "missing" : "unreadable");
        return;
    }
    // The trainer replaces the file by rename for every record, also with
    // the same text, and each replacement restarts the timelines. The size
    // is compared for a file rewritten in place: it can be read empty and
    // get its text within the same tick of the file system's clock.
    if (seen.state == READ && seen.device == status.st_dev && seen.inode == status.st_ino &&
        seen.size == status.st_size && seen.changed.tv_sec == status.st_mtim.tv_sec &&
        seen.changed.tv_nsec == status.st_mtim.tv_nsec) {
        close(fd);
        return;
    }
    ssize_t size = read(fd, line, sizeof line);
    close(fd);
    seen.state = READ;
    seen.device = status.st_dev;
    seen.inode = status.st_ino;
    seen.size = status.st_size;
    seen.changed = status.st_mtim;
    if (size < 0) apply(NULL, 0, "unreadable");
    else apply(line, (size_t)size, NULL);
}

static void service(unsigned index) {
    struct slot *slot = &slots[index];
    static struct uhid_event event;
    for (;;) {
        ssize_t size = read(slot->uhid, &event, sizeof event);
        if (size < 0 && errno == EINTR) continue;
        if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        if (size <= 0) {
            // uhid has no end of file. A descriptor that reports one, or
            // an error, stays readable for good and would be polled in a
            // tight loop; the pad stops instead.
            fail(index, "read", size ? -errno : 0);
            return;
        }
        if ((size_t)size < sizeof event.type) continue;
        // A reply written now would wait in the kernel for the removal,
        // with every other pad waiting behind it, and nobody is left to
        // read it.
        if (slot->closing && (event.type == UHID_GET_REPORT || event.type == UHID_SET_REPORT)) {
            log_line((int)index, slot->device->name, "request-dropped type=%u", event.type);
            continue;
        }
        switch_report(index, uhid_handle(index, slot->uhid, slot->device, &event, (size_t)size));
    }
}

// Asked to stop: the pads are removed first. A pad left behind would stay
// connected, in whatever state its last report had, for as long as any
// other process held a copy of the descriptor.
static void leave(void) {
    stamp();
    for (unsigned i = 0; i < slot_count; i++) disconnect_slot(i);
    finish_removals();
    if (!out.dump) stamp();
    log_line(-1, NULL, "exit signal=%d", (int)stop_signal);
    exit(0);
}

static void on_signal(int number) {
    stop_signal = number;
}

static void run(void) {
    uint64_t next_poll = 0;
    for (;;) {
        if (stop_signal) leave();
        stamp();
        if (removing) collect();
        if (clock_now >= next_poll) {
            poll_mode();
            stamp();
            next_poll = clock_now + MODE_POLL_US;
        }
        uint64_t wake = next_poll;
        for (unsigned i = 0; i < slot_count; i++) {
            struct slot *slot = &slots[i];
            // A late loop sends every step it owes, a few at a time so
            // that a new mode is still noticed. The reports are then the
            // same as on time, only closer together, and the log says so.
            for (int burst = 0; !slot->failed; burst++) {
                uint64_t due = epoch + step_time(slot);
                if (due > clock_now || burst == 64) {
                    if (due < wake) wake = due;
                    if (due > clock_now) slot->late = false;
                    break;
                }
                if (!slot->late && clock_now - due >= LATE_US) {
                    slot->late = true;
                    log_line((int)i, slot->device->name, "late ms=%u",
                             (unsigned)((clock_now - due) / 1000));
                }
                play(i, step_time(slot));
                slot->step++;
            }
        }
        struct pollfd fds[SLOTS + 1];
        unsigned owners[SLOTS], count = 0;
        // Only a device that exists can have something to say. What is
        // still queued on a descriptor from an earlier device is dropped
        // at the next create, and never read as the new device's.
        for (unsigned i = 0; i < slot_count; i++)
            if (slots[i].device->route == ROUTE_UHID && !slots[i].failed &&
                (slots[i].connected || slots[i].closing)) {
                fds[count].fd = slots[i].uhid;
                fds[count].events = POLLIN;
                owners[count++] = i;
            }
        fds[count].fd = wake_pipe[0];
        fds[count].events = POLLIN;
        stamp();
        uint64_t wait = wake > clock_now ? wake - clock_now : 0;
        struct timespec timeout = {(time_t)(wait / 1000000), (long)(wait % 1000000) * 1000};
        // The stop signals arrive only here, so the flag is never missed
        // between its test and the wait.
        if (ppoll(fds, count + 1, &timeout, &loop_signals) <= 0) continue;
        stamp();
        if (fds[count].revents) {
            char woken[16];
            while (read(wake_pipe[0], woken, sizeof woken) > 0) {}
            collect();
        }
        for (unsigned i = 0; i < count; i++) {
            if (fds[i].revents & POLLIN) service(owners[i]);
            else if (fds[i].revents) fail(owners[i], "poll", -fds[i].revents);
        }
    }
}

static unsigned parse_list(const char *text, int *values, unsigned room, long limit) {
    unsigned count = 0;
    while (*text) {
        char *end;
        long value = strtol(text, &end, 0);
        if (end == text || value < 0 || value > limit || count == room) return ~0u;
        for (unsigned i = 0; i < count; i++)
            if (values[i] == value) return ~0u;
        values[count++] = (int)value;
        if (*end && *end != ',') return ~0u;
        text = *end ? end + 1 : end;
    }
    return count;
}

static bool in_pool(int fd) {
    for (unsigned i = 0; i < uhid_count; i++)
        if (uhid_pool[i] == fd) return true;
    for (unsigned i = 0; i < uinput_count; i++)
        if (uinput_pool[i] == fd) return true;
    return false;
}

// The same steps as the input-lab's child (framework-input.h), in the
// order that works: groups, group, user, then the flag that stops any
// later exec from gaining privileges.
static void confine(void) {
    struct rlimit limit = {1024, 1024};
    getrlimit(RLIMIT_NOFILE, &limit);
    int top = limit.rlim_cur > 65536 ? 65536 : (int)limit.rlim_cur;
    for (int fd = 3; fd < top; fd++)
        if (!in_pool(fd)) close(fd);
    if (geteuid() == 0 && (setgroups(0, NULL) || setgid(SHELL_UID) || setuid(SHELL_UID))) {
        perror("padsim: drop");
        exit(1);
    }
    if (prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) || !getuid() || !geteuid()) {
        perror("padsim: confine");
        exit(1);
    }
    prctl(PR_SET_DUMPABLE, 0UL, 0UL, 0UL, 0UL);
}

static int dump(const char *line, long limit_ms) {
    struct pad_mode mode = {0};
    out.dump = true;
    const char *reason = parse_mode(line, strlen(line), &mode);
    if (!reason) reason = assign(&mode);
    if (reason) {
        log_line(-1, NULL, "bad-mode reason=%s", reason);
        return 1;
    }
    log_line(-1, NULL, "mode settle=0 line=%s", line);
    uint64_t limit = 0;
    for (unsigned i = 0; i < slot_count; i++) {
        uint64_t length = timeline_length(slots[i].timeline) + 500000;
        if (length > limit) limit = length;
    }
    if (limit_ms >= 0) limit = (uint64_t)limit_ms * 1000;
    // A virtual clock: every step happens exactly when it is due.
    for (;;) {
        unsigned next = 0;
        for (unsigned i = 1; i < slot_count; i++)
            if (step_time(&slots[i]) < step_time(&slots[next])) next = i;
        if (!slot_count || step_time(&slots[next]) >= limit) break;
        clock_now = step_time(&slots[next]);
        out.ms = (int64_t)(clock_now / 1000);
        if (!slots[next].failed) play(next, clock_now);
        slots[next].step++;
    }
    clock_now = limit;
    out.ms = (int64_t)(limit / 1000);
    for (unsigned i = 0; i < slot_count; i++) disconnect_slot(i);
    return 0;
}

static int usage(void) {
    fputs("usage: padsim --uhid FD[,FD...] --uinput FD[,FD...] [--dir DIR]\n"
          "              [--test-descriptors [--test-removal-ms N]]\n"
          "       padsim --dump 'MODE LINE' [--get ID[,ID...]] [--ms N]\n"
          "       padsim --list\n", stderr);
    return 2;
}

int main(int argc, char **argv) {
    const char *dump_line = NULL;
    long limit_ms = -1;
    for (int i = 1; i < argc; i++) {
        const char *value = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(argv[i], "--list")) {
            for (unsigned d = 0; d < device_count; d++) puts(devices[d].name);
            return 0;
        } else if (!strcmp(argv[i], "--test-descriptors")) {
            out.test = true;
        } else if (!value) {
            return usage();
        } else if (!strcmp(argv[i], "--uhid")) {
            uhid_count = parse_list(value, uhid_pool, UHID_POOL, 65535);
            i++;
        } else if (!strcmp(argv[i], "--uinput")) {
            uinput_count = parse_list(value, uinput_pool, UINPUT_POOL, 65535);
            i++;
        } else if (!strcmp(argv[i], "--dir")) {
            directory = value;
            i++;
        } else if (!strcmp(argv[i], "--dump")) {
            dump_line = value;
            i++;
        } else if (!strcmp(argv[i], "--get")) {
            dump_get_count = parse_list(value, dump_gets, 8, 255);
            i++;
        } else if (!strcmp(argv[i], "--ms")) {
            limit_ms = atol(value);
            i++;
        } else if (!strcmp(argv[i], "--test-removal-ms")) {
            test_removal_ms = (unsigned)atoi(value) % 10000;
            i++;
        } else {
            return usage();
        }
    }
    if (uhid_count == ~0u || uinput_count == ~0u || dump_get_count == ~0u) return usage();
    if (dump_line) return dump(dump_line, limit_ms);

    if (!uhid_count && !uinput_count) return usage();
    for (unsigned i = 0; i < uhid_count + uinput_count; i++) {
        int fd = i < uhid_count ? uhid_pool[i] : uinput_pool[i - uhid_count];
        int flags = fcntl(fd, F_GETFL);
        if (fd < 3 || flags < 0) {
            fprintf(stderr, "padsim: descriptor %d is not open\n", fd);
            return 2;
        }
        // Reads happen only after poll says so; this keeps a stray read
        // from stopping the timelines.
        if (i < uhid_count) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    for (unsigned i = 0; i < uhid_count; i++)
        for (unsigned j = 0; j < uinput_count; j++)
            if (uhid_pool[i] == uinput_pool[j]) return usage();
    signal(SIGPIPE, SIG_IGN);
    umask(022);
    confine();
    // After confine(), which closes every descriptor it was not given.
    if (pipe2(wake_pipe, O_NONBLOCK | O_CLOEXEC)) {
        perror("padsim: pipe");
        return 1;
    }
    // The three signals that ask a program to stop are held back except
    // while the loop waits. The helper threads inherit the mask and so
    // never run the handler.
    struct sigaction action = {.sa_handler = on_signal};
    sigset_t stops;
    sigemptyset(&stops);
    sigaddset(&stops, SIGTERM);
    sigaddset(&stops, SIGINT);
    sigaddset(&stops, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &stops, &loop_signals);
    sigdelset(&loop_signals, SIGTERM);
    sigdelset(&loop_signals, SIGINT);
    sigdelset(&loop_signals, SIGHUP);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    // Linux 4.4 has no NoNewPrivs line in /proc/<pid>/status, so the flag
    // is reported from inside, where the loader can read it.
    fprintf(stderr, "padsim: uid=%d gid=%d groups=%d no_new_privs=%d uhid=%u uinput=%u dir=%s\n",
            (int)getuid(), (int)getgid(), getgroups(0, NULL),
            prctl(PR_GET_NO_NEW_PRIVS, 0UL, 0UL, 0UL, 0UL), uhid_count, uinput_count, directory);
    run();
    return 0;
}
