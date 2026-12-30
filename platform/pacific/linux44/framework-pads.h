// SPDX-License-Identifier: GPL-2.0-only
// Optional Android 14 RAM lab only: simulated game controllers. Compiled
// only with -DTEST_PAD_SIM=1; PADS.md says what it is for and how to tell
// that it worked.
//
// Called once, as root, after the loader has entered the guest's tree and
// before it starts the first guest process. It leaves two children:
//
//   padsim     UID 2000, no groups, no_new_privs. It holds four uhid and
//              three uinput descriptors as 3 to 9 and plays the pads named
//              in /data/local/tmp/apptest/pad-mode.
//   pad-nodes  UID 0 with CAP_MKNOD, CAP_CHOWN and CAP_FOWNER and nothing
//              else. It puts an event node into /dev/input for every input
//              device of the pad player, and takes it away again.
//
// The guest's /dev never has a uhid or uinput node. The pool is opened
// through one node inside a directory only root can enter, which is
// removed before this code forks.
#if !ALLOCATOR || !TEST_ZYGOTE
#error "The pad player needs the guest's private /dev and Android's input stack"
#endif
// The file that includes this defines _GNU_SOURCE first and provides
// `static int logfd` (the kernel log, open for writing) and the macros
// logmsg(...) and check(x), as framework-loop.c does.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { PADS_UHID = 4, PADS_UINPUT = 3, PADS_POOL = PADS_UHID + PADS_UINPUT };
enum { PADS_ROUTE_UHID, PADS_ROUTE_UINPUT };
enum { PADS_FREE, PADS_FOREIGN, PADS_PENDING, PADS_PUBLISHED, PADS_FAILED };
#define PADS_PHYS "pacific-padsim/"
#define PADS_TAG "PacificPadSim"

// The ids the pad player can create (input/padsim/devices.c), and how. A
// uhid pad sits below the uhid device in sysfs; a uinput device of Linux
// 4.4 has no parent at all.
static const struct {
    unsigned short vendor, product;
    int route;
} pads_ids[] = {
    {0x054c, 0x05c4, PADS_ROUTE_UHID}, {0x054c, 0x09cc, PADS_ROUTE_UHID},
    {0x054c, 0x0ce6, PADS_ROUTE_UHID}, {0x054c, 0x0df2, PADS_ROUTE_UHID},
    {0x045e, 0x0b13, PADS_ROUTE_UHID}, {0x045e, 0x02fd, PADS_ROUTE_UHID},
    {0x045e, 0x0b12, PADS_ROUTE_UINPUT}, {0x28de, 0x1302, PADS_ROUTE_UINPUT},
};

// The image builder writes this header: the pad player's digest and the
// key layouts (and, on request, key character maps) to install.
struct pads_file {
    const char *path;
    const unsigned char *data;
    unsigned size;
};
#include "framework-pad-files.h"

// The guest's own trees. test_pads.py points them at a made-up tree.
static const char *pads_sys = "/sys", *pads_dev = "/dev", *pads_data = "/data";
static const char *pads_player = "/linkerconfig/padsim";

// The four steps that publish a node. The test replaces them, because a
// test without privileges cannot make a device node or give a file away.
static int pads_verify(const char *path, unsigned vendor, unsigned product, const char *phys)
    __attribute__((unused));
#ifndef PADS_MKNOD
#define PADS_MKNOD(path, number) mknod(path, S_IFCHR | 0660, number)
#define PADS_VERIFY(path, vendor, product, phys) pads_verify(path, vendor, product, phys)
#define PADS_CHOWN(path) chown(path, 1000, 1004)
#endif

struct pads_node {
    int state, seen, tries;
    char event[16];
    char target[128]; // where /sys/class/input/<event> pointed
    char input[20];
    char phys[24];
    unsigned vendor, product;
    dev_t number;
};
static struct pads_node pads_nodes[48];

static int pads_path(char *out, size_t room, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
static int pads_path(char *out, size_t room, const char *format, ...) {
    va_list list;
    va_start(list, format);
    int size = vsnprintf(out, room, format, list);
    va_end(list);
    return size < 0 || (size_t)size >= room ? -1 : 0;
}

// One short sysfs value without its newline. A value that fills the
// buffer is refused, since it may have been cut.
static int pads_read(const char *path, char *out, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    ssize_t size = read(fd, out, room);
    close(fd);
    if (size <= 0 || (size_t)size >= room) return -1;
    if (out[size - 1] == '\n') size--;
    out[size] = 0;
    return 0;
}

// A device number from sysfs. -1: the file could not be read. -2: it holds
// something else, or a number of another major.
static int pads_number(const char *path, unsigned major_wanted, dev_t *number) {
    char text[32], rest;
    unsigned a, b;
    if (pads_read(path, text, sizeof(text))) return -1;
    if (sscanf(text, "%u:%u%c", &a, &b, &rest) != 2 || a != major_wanted || b > 0xfffff) return -2;
    *number = makedev(a, b);
    return 0;
}

static int pads_digits(const char *text, size_t most) {
    size_t size = strlen(text);
    return size && size <= most && strspn(text, "0123456789") == size && (size == 1 || text[0] != '0');
}

static int pads_hex(const char *path, unsigned *value) {
    char text[8];
    if (pads_read(path, text, sizeof(text)) || strlen(text) != 4 ||
        strspn(text, "0123456789abcdef") != 4) return -1;
    *value = (unsigned)strtoul(text, NULL, 16);
    return 0;
}

// Is the input device behind /sys/class/input/<event> one of the pad
// player's? Decided from the kernel's own description of it and from
// nothing a guest process can write: the place in sysfs (below the uhid
// device, or a virtual device without parent), the phys string, and the
// vendor and product. The name is not used: hid-sony appends to it.
// 1: ours. 0: not ours. -1: it looks like ours and its device number
// cannot be read at this moment, so nothing is decided.
static int pads_ours(struct pads_node *node) {
    static const char virtual[] = "../../devices/virtual/";
    static const char hex[] = "0123456789ABCDEF";
    char folder[192], path[256], phys[sizeof(node->phys)];
    unsigned vendor = 0, product = 0, sysfs_vendor, sysfs_product;
    int route;
    if (strncmp(node->target, virtual, sizeof(virtual) - 1)) return 0;
    const char *below = node->target + sizeof(virtual) - 1, *rest = below;
    if (!strncmp(rest, "misc/uhid/", 10)) {
        // "0005:054C:05C4.0001/input/": bus, vendor, product, and a count
        // of HID devices since boot that outgrows four digits.
        route = PADS_ROUTE_UHID;
        rest += 10;
        if (strspn(rest, hex) != 4 || rest[4] != ':' || strspn(rest + 5, hex) != 4 ||
            rest[9] != ':' || strspn(rest + 10, hex) != 4 || rest[14] != '.') return 0;
        vendor = (unsigned)strtoul(rest + 5, NULL, 16);
        product = (unsigned)strtoul(rest + 10, NULL, 16);
        size_t digits = strspn(rest + 15, hex);
        if (digits < 4 || digits > 8 || strncmp(rest + 15 + digits, "/input/", 7)) return 0;
        rest += 15 + digits + 7;
    } else if (!strncmp(rest, "input/", 6)) {
        route = PADS_ROUTE_UINPUT;
        rest += 6;
    } else {
        return 0;
    }
    // "input12/event3"
    const char *slash = strchr(rest, '/');
    if (!slash || strncmp(rest, "input", 5) || (size_t)(slash - rest) >= sizeof(node->input) ||
        strcmp(slash + 1, node->event)) return 0;
    memcpy(node->input, rest, (size_t)(slash - rest));
    node->input[slash - rest] = 0;
    if (!pads_digits(node->input + 5, 10)) return 0;
    if (pads_path(folder, sizeof(folder), "%s/devices/virtual/%.*s", pads_sys,
                  (int)(slash - below), below)) return 0;
    if (pads_path(path, sizeof(path), "%s/phys", folder) || pads_read(path, phys, sizeof(phys)) ||
        strncmp(phys, PADS_PHYS, sizeof(PADS_PHYS) - 1) ||
        strlen(phys) != sizeof(PADS_PHYS) || phys[sizeof(PADS_PHYS) - 1] < '0' ||
        phys[sizeof(PADS_PHYS) - 1] > '3') return 0;
    if (pads_path(path, sizeof(path), "%s/id/vendor", folder) || pads_hex(path, &sysfs_vendor) ||
        pads_path(path, sizeof(path), "%s/id/product", folder) || pads_hex(path, &sysfs_product))
        return 0;
    if (route == PADS_ROUTE_UHID && (vendor != sysfs_vendor || product != sysfs_product)) return 0;
    unsigned known = 0;
    for (unsigned i = 0; i < sizeof(pads_ids) / sizeof(*pads_ids); i++)
        known |= pads_ids[i].vendor == sysfs_vendor && pads_ids[i].product == sysfs_product &&
                 pads_ids[i].route == route;
    if (!known) return 0;
    if (pads_path(path, sizeof(path), "%s/%s/dev", folder, node->event)) return 0;
    // Linux 4.4 shows the class link of a new device before this file and
    // takes the file away first (READ drivers/base/core.c, device_add and
    // device_del). A look that falls in between must not settle the matter.
    int number = pads_number(path, 13, &node->number);
    if (number) return number == -1 ? -1 : 0;
    memcpy(node->phys, phys, sizeof(phys));
    node->vendor = sysfs_vendor;
    node->product = sysfs_product;
    return 1;
}

// Asks the device behind a prepared node who it is. Between the read of
// sysfs and mknod the kernel may have given the number to another device.
static int pads_verify(const char *path, unsigned vendor, unsigned product, const char *phys) {
    struct input_id id = {0};
    char text[sizeof(((struct pads_node *)0)->phys) + 8] = {0};
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    int same = 0, error = ENODEV;
    if (ioctl(fd, EVIOCGID, &id) || ioctl(fd, EVIOCGPHYS(sizeof(text) - 1), text) <= 0)
        error = errno ? errno : ENODEV;
    else
        same = id.vendor == vendor && id.product == product && !strcmp(text, phys);
    close(fd);
    if (!same) errno = error;
    return same ? 0 : -1;
}

// One line for whoever listens where Android's log daemon would, in that
// daemon's datagram format: READ AOSP android-14.0.0_r50 system/logging
// liblog/logd_writer.cpp:77, 91 (the socket),
// include/private/android_logger.h:49-53 (id, thread, seconds,
// nanoseconds, packed), logger_write.cpp:341-347 (priority, tag, text).
// In this tree no log daemon is started: the loader binds the socket
// itself and writes what arrives to /data/local/tmp/fw-start
// (framework-zygote.h, launch_zygote). Nothing is lost when nobody
// listens: the kernel log has every line.
static int pads_logcat(const char *text) {
    static int sock = -1;
    struct sockaddr_un to = {.sun_family = AF_UNIX};
    struct timespec now;
    unsigned char packet[11 + 1 + sizeof(PADS_TAG) + 200] = {0}; // [0]: the main buffer
    size_t size = strlen(text), at = 11;
    if (pads_path(to.sun_path, sizeof(to.sun_path), "%s/socket/logdw", pads_dev)) return -1;
    if (sock < 0) sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (sock < 0 || clock_gettime(CLOCK_REALTIME, &now)) return -1;
    if (size > 199) size = 199;
    const uint16_t thread = (uint16_t)getpid();
    const uint32_t seconds = (uint32_t)now.tv_sec, nanoseconds = (uint32_t)now.tv_nsec;
    memcpy(packet + 1, &thread, 2);
    memcpy(packet + 3, &seconds, 4);
    memcpy(packet + 7, &nanoseconds, 4);
    packet[at++] = 5; // warning
    memcpy(packet + at, PADS_TAG, sizeof(PADS_TAG));
    at += sizeof(PADS_TAG);
    memcpy(packet + at, text, size);
    at += size + 1;
    return sendto(sock, packet, at, MSG_NOSIGNAL, (struct sockaddr *)&to, sizeof(to)) == (ssize_t)at
               ? 0 : -1;
}

static void pads_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void pads_note(const char *format, ...) {
    char text[200];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof(text), format, list);
    va_end(list);
    logmsg("pad-nodes %s\n", text);
    pads_logcat(text);
}

static int pads_shown(char *out, size_t room, const struct pads_node *node) {
    return pads_path(out, room, "%s/input/%s", pads_dev, node->event);
}

static void pads_retire(struct pads_node *node, const char *why) {
    char shown[96];
    if (node->state == PADS_PUBLISHED && !pads_shown(shown, sizeof(shown), node)) {
        int failed = unlink(shown) ? errno : 0;
        pads_note("remove %s %s %s errno=%d", node->event, node->input, why, failed);
    }
    node->state = PADS_FREE;
}

// The node has to appear with its final owner and mode: Android opens it
// when the directory reports it and does not try again. So it is made out
// of sight, checked, given away, and published with one link(). A rename
// into the directory would not be reported as a creation.
static void pads_publish(struct pads_node *node) {
    char staged[96], shown[96];
    int step = 0;
    if (pads_path(staged, sizeof(staged), "%s/.padsim/%s", pads_dev, node->event) ||
        pads_shown(shown, sizeof(shown), node)) {
        node->state = PADS_FAILED;
        return;
    }
    unlink(staged);
    if (PADS_MKNOD(staged, node->number)) step = 1;
    else if (PADS_VERIFY(staged, node->vendor, node->product, node->phys)) step = 2;
    else if (PADS_CHOWN(staged)) step = 3;
    else if (link(staged, shown)) step = 4;
    int error = errno;
    unlink(staged);
    if (!step) {
        node->state = PADS_PUBLISHED;
        pads_note("publish %s %s dev=%u:%u id=%04x:%04x phys=%s", node->event, node->input,
                  major(node->number), minor(node->number), node->vendor, node->product, node->phys);
        return;
    }
    // A device that went while it was being published fails here and is
    // gone at the next look. Anything else is tried for a second.
    if (!node->tries++) pads_note("cannot publish %s %s step=%d errno=%d", node->event, node->input, step, error);
    if (node->tries >= 20) {
        node->state = PADS_FAILED;
        pads_note("gave up on %s %s step=%d errno=%d", node->event, node->input, step, error);
    }
}

static int pads_event_name(const char *name) {
    return !strncmp(name, "event", 5) && pads_digits(name + 5, 4);
}

// One look at /sys/class/input. A node is tied to the kernel device behind
// it, not to its name: when the same event number comes back with another
// input device or another device number, the old node is removed and a new
// one is published, so that Android sees a removal and a creation.
static void pads_scan(void) {
    static int crowded;
    char path[256], target[sizeof(pads_nodes[0].target)];
    const unsigned count = sizeof(pads_nodes) / sizeof(*pads_nodes);
    if (pads_path(path, sizeof(path), "%s/class/input", pads_sys)) return;
    DIR *list = opendir(path);
    if (!list) return;
    for (unsigned i = 0; i < count; i++) pads_nodes[i].seen = 0;
    for (struct dirent *entry; (entry = readdir(list));) {
        if (!pads_event_name(entry->d_name)) continue;
        ssize_t size = readlinkat(dirfd(list), entry->d_name, target, sizeof(target));
        if (size <= 0 || (size_t)size >= sizeof(target)) continue;
        target[size] = 0;
        struct pads_node *node = NULL, *spare = NULL;
        for (unsigned i = 0; i < count; i++) {
            if (pads_nodes[i].state == PADS_FREE) {
                if (!spare) spare = &pads_nodes[i];
            } else if (!strcmp(pads_nodes[i].event, entry->d_name)) {
                node = &pads_nodes[i];
            }
        }
        if (node && strcmp(node->target, target)) {
            pads_retire(node, "replaced");
            spare = node;
            node = NULL;
        }
        if (!node) {
            if (!(node = spare)) {
                // Said once: this entry and any later one wait for a slot.
                if (!crowded) pads_note("more than %u event devices: %s waits", count, entry->d_name);
                crowded = 1;
                continue;
            }
            memset(node, 0, sizeof(*node));
            memcpy(node->event, entry->d_name, strlen(entry->d_name) + 1);
            memcpy(node->target, target, (size_t)size + 1);
            int ours = pads_ours(node);
            if (ours < 0) {
                // Not decided: the slot stays free and the next look
                // starts again.
                node->state = PADS_FREE;
                continue;
            }
            node->state = ours ? PADS_PENDING : PADS_FOREIGN;
        }
        node->seen = 1;
        if (node->state == PADS_PUBLISHED) {
            dev_t number = 0;
            int failed = pads_path(path, sizeof(path), "%s/class/input/%s/dev", pads_sys, node->event)
                             ? -1 : pads_number(path, 13, &number);
            if (failed || number != node->number) {
                // The kernel takes this file away before the class link:
                // without it the device is going. Either way the entry is
                // looked at again from the start at the next pass.
                pads_retire(node, failed == -1 ? "gone" : "changed");
                continue;
            }
        }
        if (node->state == PADS_PENDING) pads_publish(node);
    }
    closedir(list);
    for (unsigned i = 0; i < count; i++) {
        struct pads_node *node = &pads_nodes[i];
        if (node->state == PADS_FREE || node->seen) continue;
        // A listing of sysfs can leave out a live entry while another
        // entry of the directory is removed (READ Linux 4.4
        // fs/kernfs/dir.c, kernfs_dir_pos). The entry is asked for by its
        // name before it is believed gone.
        ssize_t size = pads_path(path, sizeof(path), "%s/class/input/%s", pads_sys, node->event)
                           ? -1 : readlink(path, target, sizeof(target));
        if (size > 0 && (size_t)size < sizeof(target) && strlen(node->target) == (size_t)size &&
            !memcmp(target, node->target, (size_t)size)) continue;
        pads_retire(node, "gone");
    }
}

// Root without the powers of root: the three capabilities the mirror
// needs, in the permitted, effective and bounding sets, and none other.
// CAP_MKNOD makes the node, CAP_CHOWN gives it to system:input, and
// CAP_FOWNER lets link() take a file it no longer owns where
// fs.protected_hardlinks is set.
static int pads_confine(void) {
    const uint32_t keep = 1u << CAP_CHOWN | 1u << CAP_FOWNER | 1u << CAP_MKNOD;
    struct __user_cap_header_struct head = {.version = _LINUX_CAPABILITY_VERSION_3};
    struct __user_cap_data_struct data[2] = {{.effective = keep, .permitted = keep}};
    if (setgroups(0, NULL) || setgid(0) || prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL)) return -1;
#ifdef PR_CAP_AMBIENT
    prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0UL, 0UL, 0UL);
#endif
    for (unsigned long cap = 0; cap < 64; cap++) {
        if (cap < 32 && (keep >> cap & 1)) continue;
        // EINVAL: a number above the last capability this kernel has.
        if (prctl(PR_CAPBSET_DROP, cap, 0UL, 0UL, 0UL) && errno != EINVAL) return -1;
    }
    if (syscall(SYS_capset, &head, data)) return -1;
    memset(data, 0xff, sizeof(data));
    if (syscall(SYS_capget, &head, data) || data[0].effective != keep || data[0].permitted != keep ||
        data[0].inheritable || data[1].effective || data[1].permitted || data[1].inheritable) {
        errno = EPERM;
        return -1;
    }
    for (unsigned long cap = 0; cap < 64; cap++) {
        int held = prctl(PR_CAPBSET_READ, cap, 0UL, 0UL, 0UL);
        if (held > 0 && !(cap < 32 && (keep >> cap & 1))) {
            errno = EPERM;
            return -1;
        }
    }
    return 0;
}

static void pads_mirror(void) {
    prctl(PR_SET_NAME, "pad-nodes", 0UL, 0UL, 0UL);
    for (int fd = 3; fd < 1024; fd++)
        if (fd != logfd) close(fd);
    umask(0);
    if (pads_confine()) {
        logmsg("pad-nodes cannot give up its privileges errno=%d\n", errno);
        _exit(3);
    }
    logmsg("pad-nodes pid=%d uid=%d gid=%d groups=%d capabilities=0x%08x no_new_privs=%d\n",
           (int)getpid(), (int)getuid(), (int)getgid(), getgroups(0, NULL),
           1u << CAP_CHOWN | 1u << CAP_FOWNER | 1u << CAP_MKNOD,
           prctl(PR_GET_NO_NEW_PRIVS, 0UL, 0UL, 0UL, 0UL));
    // Whoever listens on the log socket starts after this process (in this
    // tree the loader's own capture, which writes /data/local/tmp/fw-start);
    // the notice is offered until it is taken, for ten minutes.
    int noticed = 0;
    for (unsigned pass = 0;; pass++) {
        pads_scan();
        if (!noticed && pass % 20 == 0 && pass < 12000)
            noticed = !pads_logcat("simulated game controllers are enabled on this image: "
                                   "padsim " PADS_SHA256);
        usleep(50000);
    }
}

// Key layouts and key character maps for ids Android has no fitting file
// for. Android looks under /data/system/devices after the system paths.
static int pads_install(void) {
    char path[256];
    int written = 0;
    if (pads_path(path, sizeof(path), "%s/system/devices", pads_data) ||
        (mkdir(path, 0755) && errno != EEXIST) || chmod(path, 0755)) return -1;
    for (unsigned i = 0; i < sizeof(pads_files) / sizeof(*pads_files); i++) {
        const struct pads_file *file = &pads_files[i];
        const char *slash = strchr(file->path, '/');
        if (!slash || strchr(slash + 1, '/') || strstr(file->path, "..") ||
            pads_path(path, sizeof(path), "%s/system/devices/%.*s", pads_data,
                      (int)(slash - file->path), file->path) ||
            (mkdir(path, 0755) && errno != EEXIST) || chmod(path, 0755) ||
            pads_path(path, sizeof(path), "%s/system/devices/%s", pads_data, file->path)) return -1;
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0) return -1;
        int good = write(fd, file->data, file->size) == (ssize_t)file->size && !fchmod(fd, 0644);
        if (close(fd) || !good) return -1;
        written++;
    }
    return written;
}

// The child that becomes the pad player. Descriptors are put where its
// start line names them, the kernel log takes its two lines of output, and
// root is given up before the program is run.
static void pads_exec(const int *pool) {
    char null[64];
    int high[PADS_POOL + 1];
    for (int i = 0; i <= PADS_POOL; i++)
        if ((high[i] = fcntl(i < PADS_POOL ? pool[i] : logfd, F_DUPFD_CLOEXEC, 64)) < 0) _exit(2);
    for (int fd = 0; fd < 1024; fd++) {
        int kept = 0;
        for (int i = 0; i <= PADS_POOL; i++) kept |= fd == high[i];
        if (!kept) close(fd);
    }
    if (pads_path(null, sizeof(null), "%s/null", pads_dev) || open(null, O_RDONLY) != 0 ||
        dup2(high[PADS_POOL], 1) != 1 || dup2(high[PADS_POOL], 2) != 2) _exit(2);
    for (int i = 0; i < PADS_POOL; i++)
        if (dup2(high[i], 3 + i) != 3 + i) _exit(2);
    for (int i = 0; i <= PADS_POOL; i++) close(high[i]);
    if (setgroups(0, NULL) || setgid(2000) || setuid(2000) ||
        prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL)) _exit(3);
    if (getuid() != 2000 || geteuid() != 2000 || getgid() != 2000) _exit(3);
    clearenv();
    execl(pads_player, "padsim", "--uhid", "3,4,5,6", "--uinput", "7,8,9", (char *)NULL);
    _exit(127);
}

// Called after chroot, before the first guest process.
static void pads_start(void) {
    static const char *const kinds[2] = {"uhid", "uinput"};
    static const int counts[2] = {PADS_UHID, PADS_UINPUT};
    char path[160], staging[96], node[112];
    struct stat hidden, shown;
    dev_t numbers[2];
    int pool[PADS_POOL], opened = 0, failed = 0;
    for (int kind = 0; kind < 2; kind++) {
        if (pads_path(path, sizeof(path), "%s/%s", pads_dev, kinds[kind]) || !lstat(path, &hidden)) {
            logmsg(PADS_TAG " refused: %s exists in the guest\n", path);
            return;
        }
    }
    for (int kind = 0; kind < 2; kind++) {
        if (pads_path(path, sizeof(path), "%s/class/misc/%s/dev", pads_sys, kinds[kind]) ||
            pads_number(path, 10, &numbers[kind])) {
            logmsg(PADS_TAG " unavailable: the kernel has no %s\n", kinds[kind]);
            return;
        }
    }
    // Android watches /dev/input. The staging directory is on the same
    // file system, which link() needs, and closed to everyone but root.
    if (pads_path(path, sizeof(path), "%s/input", pads_dev) ||
        pads_path(staging, sizeof(staging), "%s/.padsim", pads_dev) ||
        pads_path(node, sizeof(node), "%s/pool", staging) ||
        (mkdir(path, 0755) && errno != EEXIST) || chmod(path, 0755) || mkdir(staging, 0700)) {
        logmsg(PADS_TAG " unavailable: directories errno=%d\n", errno);
        return;
    }
    // From here on a start that fails takes its staging directory along.
    if (chown(staging, 0, 0) || chmod(staging, 0700) || lstat(staging, &hidden) || stat(path, &shown) ||
        !S_ISDIR(hidden.st_mode) || !S_ISDIR(shown.st_mode) || hidden.st_dev != shown.st_dev) {
        failed = errno;
        rmdir(staging);
        logmsg(PADS_TAG " unavailable: directories errno=%d\n", failed);
        return;
    }
    for (int kind = 0; kind < 2 && !failed; kind++) {
        if (mknod(node, S_IFCHR | 0600, numbers[kind])) {
            failed = errno ? errno : EIO;
            break;
        }
        for (int i = 0; i < counts[kind] && !failed; i++) {
            int fd = open(node, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
            if (fd < 0) {
                failed = errno ? errno : EIO;
                break;
            }
            pool[opened++] = fd;
            if (fstat(fd, &hidden) || !S_ISCHR(hidden.st_mode) || hidden.st_rdev != numbers[kind])
                failed = ENODEV;
        }
        // A node that cannot be removed would be a way to uhid or uinput.
        check(!unlink(node));
    }
    if (failed) {
        for (int i = 0; i < opened; i++) close(pool[i]);
        rmdir(staging);
        logmsg(PADS_TAG " unavailable: pool errno=%d\n", failed);
        return;
    }
    int files = pads_install();
    if (files < 0) logmsg(PADS_TAG " key layouts not installed errno=%d\n", errno);
    pid_t player = fork();
    check(player >= 0);
    if (!player) pads_exec(pool);
    // Nothing else may hold the pool: the kernel removes a device when the
    // last copy of its descriptor is closed, and only the player's counts.
    for (int i = 0; i < opened; i++) close(pool[i]);
    usleep(200000);
    int status = 0;
    if (waitpid(player, &status, WNOHANG)) {
        rmdir(staging);
        logmsg(PADS_TAG " unavailable: padsim exited status=%d\n", status);
        return;
    }
    pid_t mirror = fork();
    check(mirror >= 0);
    if (!mirror) {
        pads_mirror();
        _exit(0);
    }
    logmsg(PADS_TAG ": simulated game controllers are enabled on this image. padsim pid=%d "
           "sha256=" PADS_SHA256 " uhid=%d uinput=%d, pad-nodes pid=%d, input files=%d sha256="
           PADS_FILES_SHA256 "\n", (int)player, PADS_UHID, PADS_UINPUT, (int)mirror, files);
}
