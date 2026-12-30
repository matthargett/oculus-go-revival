// Lab only. Lists every evdev node as it appears, with the identity and
// capability bits the kernel gives it, and prints every event it delivers.
// It stands where Android's EventHub would: it learns of nodes from the
// directory alone and reads nothing but what the kernel reports.
//
// usage: evread OUTPUT [DIRECTORY]
//
// Lines, with times in seconds of CLOCK_MONOTONIC:
//   N <time> add <node>      followed by indented lines that describe it
//   N <time> del <node>
//   E <time> <node> <TYPE> <code> <value>     (the kernel's event time)
//   E <time> <node> SYN                       (end of one report)
//
// Code names are those of Linux v4.4 include/uapi/linux/input-event-codes.h
// as the build's own headers spell them. Eight key codes that 4.4 does not
// name are spelled as v7.3 of that file names them (:600-608).
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <linux/input.h>

#define NODES 16
#define BITS(n) (((n) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))

struct name {
    unsigned code;
    const char *text;
};
#define N(c) {c, #c}
static const struct name key_names[] = {
    N(BTN_SOUTH), N(BTN_EAST), N(BTN_C), N(BTN_NORTH), N(BTN_WEST), N(BTN_Z),
    N(BTN_TL), N(BTN_TR), N(BTN_TL2), N(BTN_TR2), N(BTN_SELECT), N(BTN_START),
    N(BTN_MODE), N(BTN_THUMBL), N(BTN_THUMBR),
    N(BTN_TRIGGER), N(BTN_THUMB), N(BTN_THUMB2), N(BTN_TOP), N(BTN_TOP2),
    N(BTN_PINKIE), N(BTN_BASE), N(BTN_BASE2), N(BTN_BASE3), N(BTN_BASE4),
    N(BTN_BASE5), N(BTN_BASE6), N(BTN_DEAD),
    N(BTN_LEFT), N(BTN_RIGHT), N(BTN_MIDDLE),
    N(BTN_TOUCH), N(BTN_TOOL_FINGER), N(BTN_TOOL_DOUBLETAP),
    N(BTN_DPAD_UP), N(BTN_DPAD_DOWN), N(BTN_DPAD_LEFT), N(BTN_DPAD_RIGHT),
    {0x224, "BTN_GRIPL"}, {0x225, "BTN_GRIPR"}, {0x226, "BTN_GRIPL2"}, {0x227, "BTN_GRIPR2"},
    N(KEY_BACK), N(KEY_HOMEPAGE), N(KEY_RECORD), N(KEY_MENU), N(KEY_HOME),
    N(KEY_UNKNOWN),
};
static const struct name abs_names[] = {
    N(ABS_X), N(ABS_Y), N(ABS_Z), N(ABS_RX), N(ABS_RY), N(ABS_RZ),
    N(ABS_THROTTLE), N(ABS_RUDDER), N(ABS_WHEEL), N(ABS_GAS), N(ABS_BRAKE),
    N(ABS_HAT0X), N(ABS_HAT0Y), N(ABS_HAT1X), N(ABS_HAT1Y),
    N(ABS_HAT2X), N(ABS_HAT2Y), N(ABS_HAT3X), N(ABS_HAT3Y),
    N(ABS_MISC), N(ABS_MT_SLOT), N(ABS_MT_POSITION_X), N(ABS_MT_POSITION_Y),
    N(ABS_MT_TRACKING_ID),
};
static const struct name msc_names[] = {N(MSC_SCAN), N(MSC_TIMESTAMP)};
static const struct name prop_names[] = {
    N(INPUT_PROP_POINTER), N(INPUT_PROP_DIRECT), N(INPUT_PROP_BUTTONPAD),
    N(INPUT_PROP_ACCELEROMETER),
};
static const struct name type_names[] = {
    {EV_SYN, "SYN"}, {EV_KEY, "KEY"}, {EV_REL, "REL"}, {EV_ABS, "ABS"}, {EV_MSC, "MSC"},
    {EV_SW, "SW"}, {EV_LED, "LED"}, {EV_SND, "SND"}, {EV_REP, "REP"}, {EV_FF, "FF"},
};
#define COUNT(t) (sizeof(t) / sizeof *(t))

static const char *name_of(const struct name *names, size_t count, unsigned code) {
    static char number[4][12];
    static unsigned turn;
    for (size_t i = 0; i < count; i++)
        if (names[i].code == code) return names[i].text;
    char *text = number[turn++ & 3];
    snprintf(text, sizeof number[0], "0x%x", code);
    return text;
}

static struct {
    int fd;
    char node[24];
} nodes[NODES];
static int output;
static char pending[1 << 16];
static size_t pending_size;

static void flush(void) {
    size_t at = 0;
    while (at < pending_size) {
        ssize_t wrote = write(output, pending + at, pending_size - at);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) exit(1);
        at += (size_t)wrote;
    }
    pending_size = 0;
}

static void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *format, ...) {
    va_list arguments;
    if (pending_size + 512 > sizeof pending) flush();
    va_start(arguments, format);
    pending_size += (size_t)vsnprintf(pending + pending_size, 512, format, arguments);
    va_end(arguments);
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int bit(const unsigned long *bits, unsigned index) {
    return bits[index / (8 * sizeof(long))] >> (index % (8 * sizeof(long))) & 1;
}

static void say_bits(int fd, const char *label, unsigned type, unsigned max,
                     const struct name *names, size_t count) {
    unsigned long bits[BITS(KEY_CNT)] = {0};
    int any = 0;
    if (ioctl(fd, EVIOCGBIT(type, sizeof bits), bits) < 0) return;
    for (unsigned code = 0; code <= max; code++) {
        if (!bit(bits, code)) continue;
        say("%s%s", any++ ? " " : label, name_of(names, count, code));
    }
    if (any) say("\n");
}

// The device behind a node, as sysfs names it: the path shows what created
// it (a uhid device, or nothing for uinput on this kernel), and the HID
// device's driver link shows which driver bound.
static void say_parent(const char *node) {
    char link[64], path[PATH_MAX], driver[PATH_MAX];
    snprintf(link, sizeof link, "/sys/class/input/%s/device", node);
    if (!realpath(link, path)) return;
    say("  sysfs %s\n", path);
    snprintf(link, sizeof link, "/sys/class/input/%s/device/device/driver", node);
    ssize_t size = readlink(link, driver, sizeof driver - 1);
    if (size < 0) {
        say("  driver none\n");
        return;
    }
    driver[size] = 0;
    const char *base = strrchr(driver, '/');
    say("  driver %s\n", base ? base + 1 : driver);
}

static void describe(int fd, const char *node) {
    char text[256];
    struct input_id id;
    unsigned long types[BITS(EV_CNT)] = {0}, props[BITS(INPUT_PROP_CNT)] = {0};
    unsigned long axes[BITS(ABS_CNT)] = {0}, keys[BITS(KEY_CNT)] = {0};
    int any = 0;

    memset(text, 0, sizeof text);
    if (ioctl(fd, EVIOCGNAME(sizeof text - 1), text) >= 0) say("  name \"%s\"\n", text);
    if (ioctl(fd, EVIOCGID, &id) >= 0)
        say("  id bus=%04x vendor=%04x product=%04x version=%04x\n", id.bustype, id.vendor,
            id.product, id.version);
    memset(text, 0, sizeof text);
    if (ioctl(fd, EVIOCGPHYS(sizeof text - 1), text) >= 0) say("  phys \"%s\"\n", text);
    else say("  phys none\n");
    memset(text, 0, sizeof text);
    if (ioctl(fd, EVIOCGUNIQ(sizeof text - 1), text) >= 0) say("  uniq \"%s\"\n", text);
    else say("  uniq none\n");
    say_parent(node);

    ioctl(fd, EVIOCGPROP(sizeof props), props);
    for (unsigned p = 0; p < INPUT_PROP_CNT; p++)
        if (bit(props, p))
            say("%s%s", any++ ? " " : "  props ", name_of(prop_names, COUNT(prop_names), p));
    say(any ? "\n" : "  props none\n");

    ioctl(fd, EVIOCGBIT(0, sizeof types), types);
    say("  types");
    for (unsigned t = 0; t < EV_CNT; t++)
        if (bit(types, t)) say(" %s", name_of(type_names, COUNT(type_names), t));
    say("\n");
    say_bits(fd, "  keys ", EV_KEY, KEY_MAX, key_names, COUNT(key_names));
    // Keys already down and axis values at the moment of opening: what a
    // reader that arrives late has to start from.
    ioctl(fd, EVIOCGKEY(sizeof keys), keys);
    any = 0;
    for (unsigned k = 0; k <= KEY_MAX; k++)
        if (bit(keys, k))
            say("%s%s", any++ ? " " : "  down ", name_of(key_names, COUNT(key_names), k));
    if (any) say("\n");
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes);
    for (unsigned a = 0; a <= ABS_MAX; a++) {
        struct input_absinfo info;
        if (!bit(axes, a) || ioctl(fd, EVIOCGABS(a), &info) < 0) continue;
        say("  abs %s min=%d max=%d fuzz=%d flat=%d res=%d value=%d\n",
            name_of(abs_names, COUNT(abs_names), a), info.minimum, info.maximum, info.fuzz,
            info.flat, info.resolution, info.value);
    }
    say_bits(fd, "  msc ", EV_MSC, MSC_MAX, msc_names, COUNT(msc_names));
}

static void add(const char *directory, const char *node) {
    char path[PATH_MAX];
    int clock = CLOCK_MONOTONIC;
    if (strncmp(node, "event", 5)) return;
    for (unsigned i = 0; i < NODES; i++)
        if (nodes[i].fd >= 0 && !strcmp(nodes[i].node, node)) return;
    snprintf(path, sizeof path, "%s/%s", directory, node);
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        say("N %.6f fail %s open=%d\n", now(), node, errno);
        return;
    }
    for (unsigned i = 0; i < NODES; i++) {
        if (nodes[i].fd >= 0) continue;
        nodes[i].fd = fd;
        snprintf(nodes[i].node, sizeof nodes[i].node, "%s", node);
        // Event times on the clock every other line of the run uses.
        ioctl(fd, EVIOCSCLOCKID, &clock);
        say("N %.6f add %s\n", now(), node);
        describe(fd, node);
        return;
    }
    close(fd);
}

static void drop(unsigned index) {
    if (nodes[index].fd < 0) return;
    say("N %.6f del %s\n", now(), nodes[index].node);
    close(nodes[index].fd);
    nodes[index].fd = -1;
}

static void drain(unsigned index) {
    struct input_event events[64];
    for (;;) {
        ssize_t size = read(nodes[index].fd, events, sizeof events);
        if (size < 0 && errno == EINTR) continue;
        if (size < 0 && errno == EAGAIN) return;
        if (size <= 0) {
            // ENODEV: the device went away under the open node.
            drop(index);
            return;
        }
        for (size_t i = 0; i < (size_t)size / sizeof *events; i++) {
            const struct input_event *e = &events[i];
            const char *node = nodes[index].node;
            double at = (double)e->time.tv_sec + (double)e->time.tv_usec / 1e6;
            if (e->type == EV_SYN && e->code == SYN_REPORT) {
                say("E %.6f %s SYN\n", at, node);
                continue;
            }
            const char *code = e->type == EV_KEY ? name_of(key_names, COUNT(key_names), e->code)
                : e->type == EV_ABS ? name_of(abs_names, COUNT(abs_names), e->code)
                : e->type == EV_MSC ? name_of(msc_names, COUNT(msc_names), e->code)
                : name_of(NULL, 0, e->code);
            say("E %.6f %s %s %s %d\n", at, node,
                name_of(type_names, COUNT(type_names), e->type), code, e->value);
        }
    }
}

int main(int argc, char **argv) {
    const char *directory = argc > 2 ? argv[2] : "/dev/input";
    if (argc < 2) {
        fputs("usage: evread OUTPUT [DIRECTORY]\n", stderr);
        return 2;
    }
    output = open(argv[1], O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (output < 0 || watch < 0 || inotify_add_watch(watch, directory, IN_CREATE | IN_DELETE) < 0) {
        perror("evread");
        return 1;
    }
    for (unsigned i = 0; i < NODES; i++) nodes[i].fd = -1;
    // Nodes that were there before the watch.
    for (unsigned n = 0; n < 64; n++) {
        char node[24], path[PATH_MAX];
        snprintf(node, sizeof node, "event%u", n);
        snprintf(path, sizeof path, "%s/%s", directory, node);
        if (!access(path, F_OK)) add(directory, node);
    }
    say("N %.6f watching %s\n", now(), directory);
    flush();

    for (;;) {
        struct pollfd fds[NODES + 1] = {{.fd = watch, .events = POLLIN}};
        unsigned owners[NODES + 1], count = 1;
        for (unsigned i = 0; i < NODES; i++)
            if (nodes[i].fd >= 0) {
                fds[count].fd = nodes[i].fd;
                fds[count].events = POLLIN;
                owners[count++] = i;
            }
        if (poll(fds, count, -1) < 0) continue;
        // Events first: what a device sent before it went is still its.
        for (unsigned i = 1; i < count; i++)
            if (fds[i].revents) drain(owners[i]);
        if (fds[0].revents) {
            char buffer[4096] __attribute__((aligned(8)));
            ssize_t size = read(watch, buffer, sizeof buffer);
            for (char *at = buffer; size > 0 && at < buffer + size;) {
                const struct inotify_event *event = (const struct inotify_event *)at;
                if (event->mask & IN_CREATE) add(directory, event->name);
                if (event->mask & IN_DELETE)
                    for (unsigned i = 0; i < NODES; i++)
                        if (nodes[i].fd >= 0 && !strcmp(nodes[i].node, event->name)) drop(i);
                at += sizeof *event + event->len;
            }
        }
        flush();
    }
}
