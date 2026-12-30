// SPDX-License-Identifier: GPL-2.0-only
// Lab only. PID 1 of the pad hook's kernel round trip (README.md).
//
// It stands where the lab loader stands when it calls the hook: root,
// inside a guest tree whose /dev is a private tmpfs without a uhid or
// uinput node, with the kernel log as its only output. It then calls
// pads_start() of ../framework-pads.h, the code the loader compiles, and
// nothing of the hook is copied here.
//
// Around it stand three more processes, all forks of this program:
//
//   watcher   UID 1000 with group 1004, as Android's input reader has
//             them. It watches /dev/input with inotify and opens a node
//             once, when the directory reports it.
//   logd      UID 1036, a datagram socket where Android's log socket is.
//   operator  UID 2000 without groups, one per command, for everything
//             the lab's shell user would type.
//
// Every line of the rig starts with "@" and a kind: "@#" a step, "@|" a
// result, "@W" the watcher, "@D" the log socket, "@L" a line of pad-log.
// The hook's own lines start with "pacific-fw:" and the pad player's with
// "padsim:", as they do on the lab image.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <linux/uinput.h>

// What the hook expects of the file that includes it (framework-loop.c:28,
// 71-72): the kernel log descriptor and the two macros, with the same text.
#define ALLOCATOR 1
#define TEST_ZYGOTE 1
static int logfd;
#define logmsg(...) dprintf(logfd, "<4>pacific-fw: " __VA_ARGS__)
#define check(x) do { if (!(x)) {int e=errno;logmsg("failed %s line=%d errno=%d\n",__FILE__,__LINE__,e);exit(1);} } while (0)
#include "framework-pads.h"

enum { SYSTEM = 1000, INPUT = 1004, LOGD = 1036, SHELL = 2000 };
#define GUEST "/guest"
#define APPTEST "/data/local/tmp/apptest"

static int rig_uinput = -1; // see open_rig_uinput()
static dev_t hidden[2];     // the device numbers of uhid and uinput

static void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *format, ...) {
    // One write is one record of the kernel log.
    char line[900];
    va_list arguments;
    line[0] = '@';
    va_start(arguments, format);
    int size = 1 + vsnprintf(line + 1, sizeof line - 2, format, arguments);
    va_end(arguments);
    if (size > (int)sizeof line - 2) size = sizeof line - 2;
    if (line[size - 1] != '\n') line[size++] = '\n';
    if (write(1, line, (size_t)size) < 0) {}
}

static void die(const char *what) {
    say("| FATAL %s: %s", what, strerror(errno));
    sync();
    reboot(RB_POWER_OFF);
    _exit(1);
}

static void pause_ms(unsigned ms) {
    struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000};
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

static ssize_t slurp(const char *path, char *out, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t total = 0, size;
    while ((size_t)total < room - 1 && (size = read(fd, out + total, room - 1 - (size_t)total)) > 0)
        total += size;
    close(fd);
    out[total] = 0;
    while (total && out[total - 1] == '\n') out[--total] = 0;
    return total;
}

static const char *error_name(int error) {
    static char other[16];
    switch (error) {
    case 0: return "ok";
    case EPERM: return "EPERM";
    case ENOENT: return "ENOENT";
    case EACCES: return "EACCES";
    case EEXIST: return "EEXIST";
    case ENODEV: return "ENODEV";
    case ESRCH: return "ESRCH";
    case EAGAIN: return "EAGAIN";
    }
    snprintf(other, sizeof other, "errno=%d", error);
    return other;
}

// Runs `work` as another user and gives back what it returned: an errno
// value, or 0.
static int as_user(int uid, int group, int (*work)(const char *), const char *argument) {
    pid_t pid = fork();
    if (pid < 0) die("fork");
    if (!pid) {
        gid_t groups[1] = {(gid_t)group};
        if (setgroups(group ? 1 : 0, groups) || setgid((gid_t)uid) || setuid((uid_t)uid) ||
            prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL)) _exit(255);
        _exit(work(argument) & 0xff);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return 255;
    return WEXITSTATUS(status);
}

static pid_t find_process(const char *name) {
    char path[64], text[64];
    for (pid_t pid = 2; pid < 4096; pid++) {
        snprintf(path, sizeof path, "/proc/%d/comm", (int)pid);
        if (slurp(path, text, sizeof text) > 0 && !strcmp(text, name)) return pid;
    }
    return -1;
}

static void show_process(const char *name) {
    static const char *const wanted[] = {"State:", "PPid:", "Uid:", "Gid:", "Groups:", "CapInh:",
                                         "CapPrm:", "CapEff:", "CapBnd:"};
    char path[64], text[4096], target[128];
    pid_t pid = find_process(name);
    if (pid < 0) {
        say("| process %s: none", name);
        return;
    }
    snprintf(path, sizeof path, "/proc/%d/status", (int)pid);
    if (slurp(path, text, sizeof text) < 0) return;
    char *place = NULL;
    for (char *line = strtok_r(text, "\n", &place); line; line = strtok_r(NULL, "\n", &place))
        for (unsigned i = 0; i < sizeof wanted / sizeof *wanted; i++)
            if (!strncmp(line, wanted[i], strlen(wanted[i]))) {
                for (char *c = line; *c; c++)
                    if (*c == '\t') *c = ' ';
                if (!strncmp(line, "PPid:", 5)) say("| %s PPid: %s", name, atoi(line + 5) == 1 ? "the loader" : line + 6);
                else if (!strncmp(line, "State:", 6)) say("| %s State: %s", name, strchr(line, 'Z') ? "ended, not collected" : "alive");
                else if (!strncmp(line, "Groups:", 7)) say("| %s Groups: %s", name, line[strspn(line + 7, " ") + 7] ? line + 8 : "none");
                else say("| %s %s", name, line);
            }
    for (int fd = 0; fd < 128; fd++) {
        snprintf(path, sizeof path, "/proc/%d/fd/%d", (int)pid, fd);
        ssize_t size = readlink(path, target, sizeof target - 1);
        if (size < 0) continue;
        target[size] = 0;
        char *number = strstr(target, ":[");
        if (number) number[1] = 0; // "pipe:" and "socket:" without the kernel's count
        say("| %s fd %d -> %s", name, fd, target);
    }
}

// Every process that still holds a descriptor of the pool.
static void show_holders(void) {
    char path[64], target[128], name[64];
    unsigned total = 0;
    for (pid_t pid = 1; pid < 4096; pid++) {
        unsigned count = 0;
        for (int fd = 0; fd < 128; fd++) {
            snprintf(path, sizeof path, "/proc/%d/fd/%d", (int)pid, fd);
            ssize_t size = readlink(path, target, sizeof target - 1);
            if (size < 0) continue;
            target[size] = 0;
            count += !strncmp(target, "/dev/.padsim/pool", 17);
        }
        if (!count) continue;
        snprintf(path, sizeof path, "/proc/%d/comm", (int)pid);
        if (slurp(path, name, sizeof name) < 0) strcpy(name, "?");
        say("| pool descriptors held by %s: %u", pid == 1 ? "the loader" : name, count);
        total += count;
    }
    say("| pool descriptors held in all: %u", total);
}

static int by_name(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// Lists a tree with what the guest would see of each entry, and counts
// the nodes that lead to uhid or uinput.
static unsigned walk(const char *path, int print) {
    char *names[128], child[256];
    unsigned count = 0, found = 0;
    DIR *directory = opendir(path);
    if (!directory) return 0;
    for (struct dirent *entry; (entry = readdir(directory)) && count < 128;)
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) names[count++] = strdup(entry->d_name);
    closedir(directory);
    qsort(names, count, sizeof *names, by_name);
    for (unsigned i = 0; i < count; i++) {
        struct stat info;
        snprintf(child, sizeof child, "%s%s%s", path, path[1] ? "/" : "", names[i]);
        free(names[i]);
        if (lstat(child, &info)) continue;
        int device = S_ISCHR(info.st_mode) || S_ISBLK(info.st_mode);
        if (S_ISCHR(info.st_mode) && (info.st_rdev == hidden[0] || info.st_rdev == hidden[1])) found++;
        if (print && device)
            say("|   %s %s %04o %d:%d dev=%u:%u", child, S_ISCHR(info.st_mode) ? "chr" : "blk",
                (unsigned)info.st_mode & 07777, (int)info.st_uid, (int)info.st_gid, major(info.st_rdev),
                minor(info.st_rdev));
        else if (print)
            say("|   %s %s %04o %d:%d", child,
                S_ISDIR(info.st_mode) ? "dir" : S_ISSOCK(info.st_mode) ? "socket" : S_ISREG(info.st_mode) ? "file" : "other",
                (unsigned)info.st_mode & 07777, (int)info.st_uid, (int)info.st_gid);
        if (S_ISDIR(info.st_mode)) found += walk(child, print);
    }
    return found;
}

// After every step: is there a way to uhid or uinput anywhere in the
// guest's tree? /proc and /sys hold no device nodes and are left out.
static void show_nodes(void) {
    static const char *const trees[] = {"/dev", "/data", "/linkerconfig"};
    unsigned found = 0;
    for (unsigned i = 0; i < sizeof trees / sizeof *trees; i++) found += walk(trees[i], 0);
    say("| nodes of uhid or uinput in the guest: %u", found);
}

static void show_input(void) {
    char *names[64], path[128], target[192];
    unsigned count = 0;
    DIR *directory = opendir("/sys/class/input");
    for (struct dirent *entry; directory && (entry = readdir(directory)) && count < 64;)
        if (!strncmp(entry->d_name, "event", 5)) names[count++] = strdup(entry->d_name);
    if (directory) closedir(directory);
    qsort(names, count, sizeof *names, by_name);
    say("| kernel: %u event devices", count);
    for (unsigned i = 0; i < count; i++) {
        snprintf(path, sizeof path, "/sys/class/input/%s", names[i]);
        ssize_t size = readlink(path, target, sizeof target - 1);
        target[size < 0 ? 0 : size] = 0;
        say("|   %s -> %s", names[i], target + (strncmp(target, "../../devices/", 14) ? 0 : 14));
        free(names[i]);
    }
    say("| /dev/input and the staging directory:");
    walk("/dev/input", 1);
    walk("/dev/.padsim", 1);
}

// ---- the three stand-ins --------------------------------------------------

// Android's input reader, as far as the hook is concerned (the design's
// reading of EventHub.cpp): a watch for IN_CREATE and IN_DELETE on the
// directory, one open of a node when it is reported, no second try.
static void watcher(void) {
    struct { char name[24]; int fd; unsigned events; } held[16] = {{{0}, 0, 0}};
    gid_t groups[1] = {INPUT};
    if (setgroups(1, groups) || setgid(SYSTEM) || setuid(SYSTEM)) _exit(1);
    prctl(PR_SET_NAME, "watcher", 0UL, 0UL, 0UL);
    int notify = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (notify < 0 || inotify_add_watch(notify, "/dev/input", IN_CREATE | IN_DELETE) < 0) _exit(1);
    say("W watching /dev/input uid=%d gid=%d groups=%d", (int)getuid(), (int)getgid(), (int)groups[0]);
    for (;;) {
        struct pollfd polled[17] = {{.fd = notify, .events = POLLIN}};
        unsigned count = 1, slot[17];
        for (unsigned i = 0; i < 16; i++)
            if (held[i].name[0] && held[i].fd >= 0) {
                slot[count] = i;
                polled[count++] = (struct pollfd){.fd = held[i].fd, .events = POLLIN};
            }
        if (poll(polled, count, -1) < 0) continue;
        for (unsigned p = 1; p < count; p++) {
            struct input_event events[64];
            ssize_t size;
            while ((size = read(polled[p].fd, events, sizeof events)) > 0)
                held[slot[p]].events += (unsigned)size / sizeof *events;
            if (size < 0 && errno == ENODEV) {
                // What the input reader takes as "removed": it closes.
                say("W gone %s read=ENODEV", held[slot[p]].name);
                close(held[slot[p]].fd);
                held[slot[p]].fd = -1;
            }
        }
        char buffer[4096];
        ssize_t size = read(notify, buffer, sizeof buffer);
        for (ssize_t at = 0; at < size;) {
            struct inotify_event *event = (struct inotify_event *)(buffer + at);
            at += (ssize_t)sizeof *event + event->len;
            unsigned i = 0;
            if (event->mask & IN_CREATE) {
                char path[64], name[80] = "", phys[64] = "";
                struct stat info = {0};
                struct input_id id = {0};
                snprintf(path, sizeof path, "/dev/input/%s", event->name);
                int failed = lstat(path, &info) ? errno : 0;
                int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
                int refused = fd < 0 ? errno : 0;
                if (fd >= 0) {
                    ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
                    ioctl(fd, EVIOCGPHYS(sizeof phys - 1), phys);
                    ioctl(fd, EVIOCGID, &id);
                }
                // The link count is left out: it is 2 for as long as the
                // mirror has not removed its own name, and nothing reads it.
                say("W create %s lstat=%s %s owner=%d:%d mode=%04o dev=%u:%u open=%s "
                    "id=%04x:%04x:%04x phys=\"%s\" name=\"%s\"", event->name, error_name(failed),
                    S_ISCHR(info.st_mode) ? "chr" : "not-a-device", (int)info.st_uid, (int)info.st_gid,
                    (unsigned)info.st_mode & 07777, major(info.st_rdev),
                    minor(info.st_rdev), error_name(refused), id.bustype, id.vendor, id.product, phys, name);
                while (i < 16 && held[i].name[0]) i++;
                if (i < 16) {
                    snprintf(held[i].name, sizeof held[i].name, "%s", event->name);
                    held[i].fd = fd;
                    held[i].events = 0;
                }
            } else if (event->mask & IN_DELETE) {
                while (i < 16 && strcmp(held[i].name, event->name)) i++;
                if (i == 16) {
                    say("W delete %s never-opened", event->name);
                    continue;
                }
                say("W delete %s descriptor=%s events=%s", event->name,
                    held[i].fd < 0 ? "closed-on-ENODEV" : "open", held[i].events ? "some" : "none");
                if (held[i].fd >= 0) close(held[i].fd);
                held[i].name[0] = 0;
            }
        }
    }
}

// Where Android's log daemon listens. The socket has the mode Android
// gives it; the hook's notice is one datagram.
static void logd(void) {
    struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = "/dev/socket/logdw"};
    unsigned char packet[512];
    // Android's init makes the socket and hands it over ("socket logdw
    // dgram+passcred 0222 logd logd" in logd.rc of AOSP, from memory): any
    // user may write to it, also a root that has given up its powers.
    int sock = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0 || bind(sock, (struct sockaddr *)&at, sizeof at) || chown(at.sun_path, LOGD, LOGD) ||
        chmod(at.sun_path, 0222)) _exit(1);
    if (setgroups(0, NULL) || setgid(LOGD) || setuid(LOGD)) _exit(1);
    prctl(PR_SET_NAME, "logd-stand-in", 0UL, 0UL, 0UL);
    say("D listening on %s", at.sun_path);
    for (;;) {
        ssize_t size = recv(sock, packet, sizeof packet - 1, 0);
        if (size < 14) continue;
        packet[size] = 0;
        const char *tag = (const char *)packet + 12;
        const char *text = tag + strlen(tag) + 1;
        say("D buffer=%u priority=%u tag=%s text=%s", packet[0], packet[11], tag,
            text < (const char *)packet + size ? text : "");
    }
}

// The operator's commands, each run as UID 2000.
static int op_mode(const char *text) {
    // The pad player's README: write beside, chmod 644, rename over.
    int fd = open(APPTEST "/pad-mode.new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return errno;
    if (dprintf(fd, "%s\n", text) < 0 || fchmod(fd, 0644) || close(fd)) return errno;
    if (rename(APPTEST "/pad-mode.new", APPTEST "/pad-mode")) return errno;
    // Then wait for the player's own line, as the trainer does: 0.2 s
    // steps, 3 s at most.
    char want[192], log[4096];
    snprintf(want, sizeof want, " mode settle=");
    for (int tries = 0; tries < 15; tries++) {
        pause_ms(200);
        if (slurp(APPTEST "/pad-log", log, sizeof log) <= 0) continue;
        char *line = strstr(log, want), *end = line ? strchr(line, '\n') : NULL;
        if (end) *end = 0;
        char *found = line ? strstr(line, " line=") : NULL;
        if (found && !strcmp(found + 6, text)) return 0;
    }
    return EAGAIN;
}
static int op_open(const char *path) {
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
    return fd < 0 ? errno : 0;
}
static int op_list(const char *path) {
    DIR *directory = opendir(path);
    return directory ? 0 : errno;
}
static int op_create(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd >= 0) unlink(path);
    return fd < 0 ? errno : 0;
}
static int op_mknod(const char *path) {
    int failed = mknod(path, S_IFCHR | 0666, hidden[0]) ? errno : 0;
    if (!failed) unlink(path);
    return failed;
}
static int op_kill0(const char *name) {
    pid_t pid = find_process(name);
    return pid < 0 ? ESRCH : kill(pid, 0) ? errno : 0;
}
static int op_term(const char *name) {
    pid_t pid = find_process(name);
    return pid < 0 ? ESRCH : kill(pid, SIGTERM) ? errno : 0;
}

static void mode(const char *text) {
    int result = as_user(SHELL, 0, op_mode, text);
    say("| uid 2000 wrote pad-mode \"%s\"; the player's mode line: %s", text,
        !result ? "seen" : result == EAGAIN ? "not seen within 3 s" : error_name(result));
}

static void show_log(void) {
    static char log[1 << 16];
    if (slurp(APPTEST "/pad-log", log, sizeof log) < 0) {
        say("| pad-log: %s", strerror(errno));
        return;
    }
    char *place = NULL;
    for (char *line = strtok_r(log, "\n", &place); line; line = strtok_r(NULL, "\n", &place))
        say("L %s", line);
}

// ---- the rig's own input devices -----------------------------------------

// The rig keeps one uinput descriptor of its own, opened before the guest
// tree exists, for devices that are not the pad player's. The lab loader
// has nothing like it.
static void open_rig_uinput(void) {
    if (mknod("/rig-uinput", S_IFCHR | 0600, hidden[1])) die("mknod");
    rig_uinput = open("/rig-uinput", O_RDWR | O_CLOEXEC);
    if (rig_uinput < 0 || unlink("/rig-uinput")) die("rig uinput");
}

static void rig_create(const char *name, unsigned vendor, unsigned product, const char *phys) {
    struct uinput_user_dev device = {.id = {.bustype = BUS_USB, .vendor = (uint16_t)vendor, .product = (uint16_t)product}};
    snprintf(device.name, sizeof device.name, "%s", name);
    int failed = ioctl(rig_uinput, UI_SET_EVBIT, EV_KEY) || ioctl(rig_uinput, UI_SET_KEYBIT, BTN_SOUTH) ||
                 (phys && ioctl(rig_uinput, UI_SET_PHYS, phys)) ||
                 write(rig_uinput, &device, sizeof device) != sizeof device ||
                 ioctl(rig_uinput, UI_DEV_CREATE);
    say("| rig: uinput device \"%s\" %04x:%04x phys=%s: %s", name, vendor, product, phys ? phys : "none",
        failed ? strerror(errno) : "created");
}

static void rig_destroy(void) {
    say("| rig: uinput device removed: %s", ioctl(rig_uinput, UI_DEV_DESTROY) ? strerror(errno) : "yes");
}

// ---- controls -------------------------------------------------------------

// Why the mirror keeps CAP_FOWNER: the same four calls from a root process
// that has CAP_MKNOD and CAP_CHOWN only. The node is the null device.
static void control_link(void) {
    pid_t pid = fork();
    if (pid < 0) die("fork");
    if (!pid) {
        const uint32_t keep = 1u << CAP_CHOWN | 1u << CAP_MKNOD;
        struct __user_cap_header_struct head = {.version = _LINUX_CAPABILITY_VERSION_3};
        struct __user_cap_data_struct data[2] = {{.effective = keep, .permitted = keep}};
        umask(0);
        if (syscall(SYS_capset, &head, data)) _exit(200);
        int failed = 0;
        if (mknod("/dev/.padsim/control", S_IFCHR | 0660, makedev(1, 3))) failed = 100 + errno;
        else if (chown("/dev/.padsim/control", SYSTEM, INPUT)) failed = 150 + errno;
        else if (link("/dev/.padsim/control", "/dev/input/control")) failed = errno;
        unlink("/dev/.padsim/control");
        unlink("/dev/input/control");
        _exit(failed);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    char value[16] = "?";
    slurp("/proc/sys/fs/protected_hardlinks", value, sizeof value);
    say("| fs.protected_hardlinks=%s: mknod, chown 1000:1004, then link() without CAP_FOWNER: %s", value,
        WIFEXITED(status) && WEXITSTATUS(status) < 100 ? error_name(WEXITSTATUS(status)) : "the control itself failed");
}

static void step(const char *title) {
    static int first = 1;
    if (!first) show_nodes();
    first = 0;
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
        say("| a child of the loader ended: status=0x%04x", status);
    say("# %s", title);
}

static void settle(void) {
    // Past the one key press of the "hold" timeline (1000 ms after a start
    // that is up to 200 ms after the mode line) and past the slowest
    // removal measured for the pad player (four pads, 881 ms).
    pause_ms(1700);
}

int main(void) {
    char text[256];
    // The loader's side of the lab: a kernel log to write to, the
    // kernel's own views, and nothing of the guest yet. This kernel has
    // no console device under qemu (../../../input/padsim/qemu/README.md),
    // so the kernel log is the transcript.
    mkdir("/proc", 0555);
    mkdir("/sys", 0555);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    if (mknod("/null", S_IFCHR | 0666, makedev(1, 3)) || mknod("/kmsg", S_IFCHR | 0600, makedev(1, 11)) ||
        open("/null", O_RDONLY) != 0 || open("/kmsg", O_WRONLY) != 1 || dup(1) != 2) _exit(1);
    logfd = open("/kmsg", O_WRONLY | O_CLOEXEC);
    unlink("/kmsg");
    unlink("/null");

    step("the kernel and the loader's side");
    if (slurp("/proc/version", text, sizeof text) > 0) say("| %s", text);
    // Android's init sets this; the lab loader is not init, so the lab
    // may run with either value. The stricter one is tested.
    int knob = open("/proc/sys/fs/protected_hardlinks", O_WRONLY);
    if (knob < 0 || write(knob, "1\n", 2) != 2) die("protected_hardlinks");
    close(knob);
    static const char *const kinds[2] = {"uhid", "uinput"};
    for (int kind = 0; kind < 2; kind++) {
        char path[64];
        unsigned a = 0, b = 0;
        snprintf(path, sizeof path, "/sys/class/misc/%s/dev", kinds[kind]);
        if (slurp(path, text, sizeof text) < 0 || sscanf(text, "%u:%u", &a, &b) != 2) die(path);
        hidden[kind] = makedev(a, b);
        say("| %s is device %u:%u", kinds[kind], a, b);
    }
    open_rig_uinput();

    // The guest tree as the loader builds it for the activity guest
    // (framework-allocator.h): /dev is a new tmpfs, mounted nosuid, with a
    // fixed list of nodes; /data is one RAM file system; the programs the
    // image brings are bound at /linkerconfig.
    step("the guest tree before the hook");
    if (mkdir(GUEST, 0755) || mount("tmpfs", GUEST, "tmpfs", 0, "mode=0755")) die("guest");
    static const char *const folders[] = {"dev", "sys", "proc", "data", "linkerconfig"};
    for (unsigned i = 0; i < sizeof folders / sizeof *folders; i++) {
        snprintf(text, sizeof text, GUEST "/%s", folders[i]);
        if (mkdir(text, 0755)) die(text);
    }
    if (mount("tmpfs", GUEST "/dev", "tmpfs", MS_NOSUID, "size=2m,mode=0755") ||
        mount("sysfs", GUEST "/sys", "sysfs", 0, NULL) || mount("proc", GUEST "/proc", "proc", 0, NULL) ||
        mount("tmpfs", GUEST "/data", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0771") ||
        mount("/framework-ld", GUEST "/linkerconfig", NULL, MS_BIND, NULL)) die("mount");
    umask(0);
    // The pad player is a static program of Android's C library, which
    // wants /dev/urandom when the kernel's pool is not ready yet. It is
    // not ready this early under qemu: without the node the player aborts
    // with "getentropy failed" and the hook reports "padsim exited
    // status=6" (MEASURED with this rig before the node was added).
    if (mknod(GUEST "/dev/null", S_IFCHR | 0666, makedev(1, 3)) ||
        mknod(GUEST "/dev/zero", S_IFCHR | 0666, makedev(1, 5)) ||
        mknod(GUEST "/dev/random", S_IFCHR | 0666, makedev(1, 8)) ||
        mknod(GUEST "/dev/urandom", S_IFCHR | 0666, makedev(1, 9)) || mkdir(GUEST "/dev/socket", 0755) ||
        mkdir(GUEST "/data/system", 0755) || mkdir(GUEST "/data/local", 0751) ||
        mkdir(GUEST "/data/local/tmp", 0771) || chown(GUEST "/data/local/tmp", SHELL, SHELL)) die("guest files");
    umask(022);
    if (chdir(GUEST) || chroot(".") || chdir("/")) die("chroot");
    say("| /dev of the guest:");
    walk("/dev", 1);

    step("the hook");
    pads_start();
    // The loader goes on to start the guest; nothing here does. Give the
    // two children time for their first lines.
    pause_ms(500);
    say("| /dev of the guest:");
    walk("/dev", 1);
    show_process("padsim");
    show_process("pad-nodes");
    show_holders();
    say("| installed for Android's key layout search:");
    walk("/data/system", 1);

    step("what the guest's users can reach");
    say("| uid 2000: list /dev/.padsim: %s", error_name(as_user(SHELL, 0, op_list, "/dev/.padsim")));
    say("| uid 1000 with group 1004: list /dev/.padsim: %s", error_name(as_user(SYSTEM, INPUT, op_list, "/dev/.padsim")));
    say("| uid 2000: create a file in /dev/input: %s", error_name(as_user(SHELL, 0, op_create, "/dev/input/event9")));
    say("| uid 1000 with group 1004: create a file in /dev/input: %s",
        error_name(as_user(SYSTEM, INPUT, op_create, "/dev/input/event9")));
    say("| uid 2000: mknod of uhid in /data/local/tmp: %s", error_name(as_user(SHELL, 0, op_mknod, "/data/local/tmp/node")));
    say("| uid 2000: signal 0 to pad-nodes: %s", error_name(as_user(SHELL, 0, op_kill0, "pad-nodes")));
    say("| uid 2000: signal 0 to padsim: %s", error_name(as_user(SHELL, 0, op_kill0, "padsim")));
    control_link();

    step("Android's side starts: the log socket and the input reader");
    if (!fork()) logd(), _exit(0);
    pause_ms(100);
    if (!fork()) watcher(), _exit(0);
    pause_ms(1500);

    // The runner's push makes the directory, some time after the player
    // has started.
    step("one pad: xbox-bt");
    if (mkdir(APPTEST, 0755) || chown(APPTEST, SHELL, SHELL)) die("apptest");
    mode("xbox-bt:hold");
    settle();
    show_input();
    char node[64] = "/dev/input/none";
    DIR *shown = opendir("/dev/input");
    for (struct dirent *entry; shown && (entry = readdir(shown));)
        if (entry->d_name[0] != '.') snprintf(node, sizeof node, "/dev/input/%.40s", entry->d_name);
    if (shown) closedir(shown);
    say("| uid 2000: open %s: %s", node, error_name(as_user(SHELL, 0, op_open, node)));
    say("| uid 1000 without group 1004: open %s: %s", node, error_name(as_user(SYSTEM, 0, op_open, node)));
    say("| uid 9999 with group 1004: open %s: %s", node, error_name(as_user(9999, INPUT, op_open, node)));
    say("| uid 9999 without it: open %s: %s", node, error_name(as_user(9999, 0, op_open, node)));
    // What the shell user can read of all this. By now pad-nodes has
    // opened and closed the node, the watcher holds it, and two of the
    // four tries above opened and closed it.
    show_log();

    step("the pad is disconnected");
    mode("off");
    settle();
    show_input();

    step("the same pad again: the event number is used again");
    mode("xbox-bt:hold");
    settle();
    show_input();

    step("two pads, one of them with three nodes under hid-sony");
    mode("ds4-bt:hold dualsense-bt:hold");
    settle();
    show_input();

    step("the uinput pads: an Xbox pad on USB and a Steam Controller");
    mode("xbox-usb:hold steam-usb:hold");
    settle();
    show_input();

    step("all four uhid descriptors");
    mode("ds4-bt:hold ds4v2-bt:hold edge-bt:hold xboxone-bt:hold");
    settle();
    show_input();
    mode("off");
    settle();
    show_input();

    step("devices that are not the pad player's are not shown");
    rig_create("Some Other Pad", 0x1234, 0x5678, NULL);
    pause_ms(300);
    show_input();
    rig_destroy();
    // The id of a uhid pad and the player's phys, but not below uhid.
    rig_create("Xbox Wireless Controller", 0x045e, 0x0b13, "pacific-padsim/0");
    pause_ms(300);
    show_input();
    rig_destroy();
    // An id of the player's uinput pads without its phys.
    rig_create("Steam Controller", 0x28de, 0x1302, "usb-xhci-hcd.0.auto-1/input0");
    pause_ms(300);
    show_input();
    rig_destroy();
    pause_ms(300);

    // What the kernel says of a uinput device is all its creator's word:
    // a device with the player's phys and one of its uinput ids is taken
    // for the player's. Only the loader and the player ever hold uinput.
    // The rig uses that for the case the mirror must not get wrong: the
    // device behind an event number changes between two of its looks.
    step("one event number, another device, between two looks of the mirror");
    rig_create("first", 0x28de, 0x1302, "pacific-padsim/3");
    pause_ms(300);
    show_input();
    pid_t mirror = find_process("pad-nodes");
    if (mirror < 0) die("pad-nodes is not there");
    kill(mirror, SIGSTOP);
    pause_ms(100);
    rig_destroy();
    rig_create("second", 0x28de, 0x1302, "pacific-padsim/3");
    kill(mirror, SIGCONT);
    pause_ms(300);
    show_input();
    rig_destroy();
    pause_ms(300);
    show_input();

    step("the stop order of the pad player's README, as uid 2000");
    mode("xbox-bt:hold");
    settle();
    mode("off");
    say("| uid 2000: SIGTERM to padsim: %s", error_name(as_user(SHELL, 0, op_term, "padsim")));
    settle();
    int status = -1;
    pid_t ended = waitpid(-1, &status, WNOHANG);
    say("| a child of the loader ended: %s status=0x%04x", ended > 0 ? "yes" : "no", status);
    show_log();
    show_input();
    show_process("padsim");
    show_process("pad-nodes");
    show_holders();

    step("after the stop a mode does nothing; there is no second start");
    mode("xbox-bt:hold");
    settle();
    show_input();

    step("done");
    say("# end");
    sync();
    reboot(RB_POWER_OFF);
    return 1;
}
