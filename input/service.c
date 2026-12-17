#include "service.h"
#include "stream.h"
#include <sys/socket.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define LAUNCHER "org.gorevival.launcher"
#define WINDOWS "/system/bin/dumpsys -t 1 window windows"

static pid_t start_launcher(void) {
    pid_t pid = fork();
    if (pid == 0) {
        execl("/system/bin/am", "am", "start", "-n", LAUNCHER "/.LauncherActivity", (char *)NULL);
        _exit(127);
    }
    if (pid < 0) perror("fork launcher");
    else fprintf(stderr, "PS edge: start " LAUNCHER "\n");
    return pid;
}

static bool pause_ms(unsigned ms) {
    return !stopped && poll(NULL, 0, (int)ms) == 0 && !stopped;
}

static bool launcher_focused(void) {
    return check_dump(WINDOWS, focused, LAUNCHER);
}

static const struct item { const char *alias, *package; } catalog[] = {
    {"cinema", "org.gorevival.cinema"},
    {"pixel", "org.gorevival.prism"},
    {"gles", "org.gorevival.prism.gles"},
    {"dawn", "org.gorevival.prism.dawn"},
};
enum { CATALOG_SIZE = sizeof catalog / sizeof catalog[0] };

static int selected_app(int expected) {
    if (expected >= 0 && check_dump(WINDOWS, focused, catalog[expected].package)) return expected;
    for (int i = 0; i < CATALOG_SIZE; ++i)
        if (i != expected && check_dump(WINDOWS, focused, catalog[i].package)) return i;
    return -1;
}

int exercise_launcher(int argc, char **argv) {
    int expected = -1;
    if (argc == 4) {
        for (int i = 0; i < CATALOG_SIZE; ++i)
            if (!strcmp(argv[3], catalog[i].alias)) expected = i;
    }
    char *end = NULL;
    long offset = argc >= 3 ? strtol(argv[2], &end, 10) : 1;
    if (argc > 4 || (argc == 4 && expected == -1) ||
        (end && (*end || end == argv[2])) || offset < -3 || offset > 3) {
        fprintf(stderr, "Usage: padmouse --exercise-launcher [OFFSET [cinema|pixel|gles|dawn]]\n");
        return 2;
    }
    // Only synthetic mode in this service. Never send navigation to an unrelated app.
    if (!launcher_focused()) {
        fprintf(stderr, "Start " LAUNCHER " first.\n");
        return 1;
    }
    int fd = create_gamepad(UNKNOWN, false);
    struct ps_button ps = {0};
    struct gamepad g = {0};
    if (!pause_ms(1200)) goto cancel;
    launcher_edge(&ps, 0);
    for (int step = 0; step <= labs(offset); ++step) {
        if (!launcher_focused() || stopped) goto cancel;
        const bool click = step == labs(offset);
        if (click) {
            g.buttons = 1u << CROSS;
            fprintf(stderr, "Synthetic Cross\n");
        } else {
            const bool stick = !strcmp(argv[1], "--exercise-stick");
            g.axis[stick ? LEFT_X : HAT_X] = (offset < 0 ? -1 : 1) * (stick ? 127 : 1);
            fprintf(stderr, "Synthetic %s %s\n", stick ? "left stick" : "D-pad", offset < 0 ? "Left" : "Right");
        }
        send_gamepad(fd, &g, false);
        bool running = pause_ms(110);
        g = (struct gamepad){0};
        send_gamepad(fd, &g, false);
        if (!running || !pause_ms(click ? 6000 : 250)) goto cancel;
    }
    close(fd);
    int actual = selected_app(expected);
    if (actual < 0) {
        fprintf(stderr, "No Prism or Cinema window focused after Cross. Stopping before PS.\n");
        return 1;
    }
    fprintf(stderr, "Selected package %s focused before PS\n", catalog[actual].package);
    bool match = expected < 0 || expected == actual;
    if (!match) fprintf(stderr, "Expected %s. Returning to launcher.\n", catalog[expected].package);
    if (stopped || !launcher_edge(&ps, 1u << PS)) return 1;
    pid_t pid = start_launcher();
    if (pid < 0) return 1;
    int status;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) return 1;
    for (int i = 0; i < 6 && pause_ms(400); ++i)
        if (launcher_focused()) {
            fprintf(stderr, "Launcher focused after synthetic PS.\n");
            return match ? 0 : 1;
        }
    fprintf(stderr, "Could not verify launcher focus.\n");
    return 1;
cancel:
    fprintf(stderr, "Stopped or launcher lost focus before input.\n");
    close(fd);
    return 1;
}

struct settings {
    bool initialize, grab;
    const char *mouse_package;
};

static bool numbered(const char *name, const char *prefix) {
    size_t len = strlen(prefix);
    if (strncmp(name, prefix, len)) return false;
    size_t count = strspn(name + len, "0123456789");
    return count && count < 8 && !name[len + count];
}

static bool bit(const unsigned char *bits, int code) {
    return (bits[code / 8] >> (code % 8)) & 1;
}

static bool matching_event(int fd, const struct hidraw_devinfo *info) {
    struct input_id id;
    unsigned char keys[(KEY_CNT + 7) / 8] = {0};
    unsigned char held[sizeof keys] = {0};
    unsigned char axes[(ABS_CNT + 7) / 8] = {0};
    if (ioctl(fd, EVIOCGID, &id) || id.bustype != info->bustype ||
        id.vendor != (uint16_t)info->vendor || id.product != (uint16_t)info->product ||
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes) < 0 ||
        ioctl(fd, EVIOCGKEY(sizeof held), held) < 0) return false;
    if (!bit(axes, ABS_X) || !bit(axes, ABS_Y) || bit(keys, KEY_A) || bit(keys, KEY_POWER) ||
        !(bit(keys, BTN_GAMEPAD) || bit(keys, BTN_JOYSTICK))) return false;
    // Don't steal a key-up that InputReader is still expecting.
    for (size_t i = 0; i < sizeof held; ++i)
        if (held[i]) return false;
    return true;
}

static int grab_stock(const char *name, const struct hidraw_devinfo *info) {
    char sys[PATH_MAX], hid[PATH_MAX], input[PATH_MAX];
    snprintf(sys, sizeof sys, "/sys/class/hidraw/%s/device", name);
    if (!realpath(sys, hid)) return -1;
    DIR *entries = opendir("/dev/input");
    if (!entries) return -1;
    int candidate = -1;
    for (struct dirent *e; (e = readdir(entries));) {
        if (!numbered(e->d_name, "event")) continue;
        snprintf(sys, sizeof sys, "/sys/class/input/%s/device", e->d_name);
        if (!realpath(sys, input) || !input_sibling(hid, input)) continue;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (fd < 0) continue;
        if (!matching_event(fd, info) || !realpath(sys, input) || !input_sibling(hid, input)) {
            close(fd);
            continue;
        }
        if (candidate >= 0) { close(candidate); close(fd); candidate = -1; break; }
        candidate = fd;
    }
    closedir(entries);
    if (candidate >= 0 && ioctl(candidate, EVIOCGRAB, 1)) { close(candidate); candidate = -1; }
    return candidate;
}

struct mouse {
    struct pointer pointer;
    int fd;
    int64_t check;
};

static void release_mouse(struct mouse *m) {
    if (m->fd >= 0) close(m->fd);
    *m = (struct mouse){.fd = -1};
}

struct motion { int64_t when; struct sample sample; };
struct touch_worker { pid_t pid; int channel; struct sample previous; };

static void mouse_loop(int channel, const char *package) {
    struct mouse m = {.fd = -1};
    while (!stopped) {
        // A held click still requires periodic focus checks. Sleep through
        // idle gamepad activity, including all gyro-only frames.
        bool held = m.fd >= 0 && m.pointer.last.pressed;
        struct pollfd p = {.fd = channel, .events = POLLIN};
        int ready = poll(&p, 1, held ? 150 : -1);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
        struct motion event = {0};
        struct change c = {0};
        int64_t now = milliseconds();
        if (ready) {
            if (recv(channel, &event, sizeof event, 0) != sizeof event) break;
            if (now - event.when > 150) {
                // Never replay a queue of old clicks after slow registration.
                if (held) release_mouse(&m);
                m.pointer = (struct pointer){0};
                continue;
            }
            c = track(&m.pointer, &event.sample);
            if (!c.dx && !c.dy && !c.wheel && !c.button_changed && !c.pressed) continue;
        }
        if (m.fd < 0) {
            if (now >= m.check && check_dump(WINDOWS, focused_2d, package)) {
                m.fd = create_mouse();
                m.pointer = (struct pointer){0};
            } else if (now >= m.check) m.check = milliseconds() + 800;
            continue;
        }
        if (!ready || now >= m.check || c.button_changed) {
            if (!check_dump(WINDOWS, focused_2d, package)) {
                release_mouse(&m);
                m.check = milliseconds() + 800;
                continue;
            }
            m.check = now + 150;
        }
        if (!ready) continue;
        if (milliseconds() - event.when > 150) {
            release_mouse(&m);
            continue;
        }
        if (!stopped && (c.dx || c.dy || c.wheel || c.button_changed)) send_mouse(m.fd, c);
    }
    release_mouse(&m);
}

// Both helpers are direct, private children. Never let a blocked dumpsys
// retain the controller, the stock event grab, or either virtual device.
static void end_child(pid_t *pid) {
    if (*pid <= 0) return;
    kill(*pid, SIGKILL);
    while (waitpid(*pid, NULL, 0) < 0 && errno == EINTR) {}
    *pid = -1;
}

static void stop_mouse(struct touch_worker *w) {
    if (w->pid <= 0) return;
    close(w->channel);
    end_child(&w->pid);
}

static void start_mouse(struct touch_worker *w, int hid, int pad, const char *package) {
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) {
        perror("mouse socketpair");
        return;
    }
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        close(pair[0]);
        close(hid);
        close(pad);
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(1);
        mouse_loop(pair[1], package);
        _exit(0);
    }
    close(pair[1]);
    if (pid < 0) {
        perror("fork mouse");
        close(pair[0]);
        return;
    }
    // Prime track() on the first observed release, never on a held press.
    *w = (struct touch_worker){.pid = pid, .channel = pair[0], .previous.pressed = true};
}

static void queue_mouse(struct touch_worker *w, const struct sample *sample, int64_t now) {
    if (!touch_changed(&w->previous, sample)) return;
    struct motion event = {.when = now, .sample = *sample};
    if (send(w->channel, &event, sizeof event, MSG_DONTWAIT | MSG_NOSIGNAL) != sizeof event) {
        // Dropping only a release could leave a button held in another app.
        // A failed or saturated worker loses its mouse for this connection.
        fprintf(stderr, "Mouse worker unavailable. Continuing with gamepad only.\n");
        stop_mouse(w);
    }
}

static pid_t check_registration(int hid, int pad, int channel, enum model model) {
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid == 0) {
        close(hid);
        close(pad);
        if (channel >= 0) close(channel);
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(1);
        const char *label = model == DS4 ? "Go Sony DS4" : "Go Sony DualSense";
        _exit(check_dump("/system/bin/dumpsys -t 1 input", gamepad_registered, label) ? 0 : 1);
    }
    if (pid < 0) perror("fork gamepad registration");
    return pid;
}

static void service_pad(int hid, const char *name, const struct hidraw_devinfo *info,
                        enum model model, const struct settings *opt) {
    const bool bt = info->bustype == BUS_BLUETOOTH;
    struct pollfd p = {.fd = hid, .events = POLLIN};
    struct attitude attitude = {0};
    struct ps_button ps = {0};
    struct touch_worker mouse = {0};
    struct publisher publisher = {0};
    struct pose_stats stats = {0};
    pid_t registration = -1;
    int pad = -1, grab = -1;
    bool pose = false, requested = false, output = false, registered = false;
    int64_t last_valid = 0, next_grab = 0, request_time = 0;
    unsigned attempts = 0;
    pid_t launcher = -1;
    fprintf(stderr, "%s %04x:%04x %s connected\n", name, (unsigned)info->vendor,
            (unsigned)info->product, bt ? "Bluetooth" : "USB");
    while (!stopped) {
        if (launcher > 0 && waitpid(launcher, NULL, WNOHANG) == launcher) launcher = -1;
        int ready = poll(&p, 1, publish_timeout(&publisher, milliseconds(), 150));
        if (ready < 0 && errno == EINTR) continue;
        if (stopped || ready < 0 || (p.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
        int64_t now = milliseconds();
        if (pad >= 0 && now - last_valid > 1500) {
            // Never swallow physical input on stale or invalid reports.
            if (grab >= 0) close(grab);
            grab = -1;
            stop_mouse(&mouse);
            end_child(&registration);
            publisher = (struct publisher){0};
            stats = (struct pose_stats){0};
            close(pad);
            pad = -1;
            pose = false;
            ps = (struct ps_button){0};
            attitude = (struct attitude){0};
        }
        if (!ready) {
            if (pad >= 0 && publish(&publisher, NULL, now)) {
                send_gamepad(pad, &publisher.last, pose);
                count_frame(&stats, &publisher.last, pose);
            }
            continue;
        }
        uint8_t packet[128];
        ssize_t len = read(hid, packet, sizeof packet);
        if (len < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (len <= 0) break;
        struct gamepad g = {0};
        bool full = read_gamepad(model, bt, packet, len, &attitude, &g);
        if (!full && (!bt || !read_simple(model, packet, len, &g))) continue;
        if (!full && opt->initialize && !requested) {
            // One request per connection. Avoid an overlapping operation with
            // an Android HID initializer by using --no-init in that case.
            requested = true;
            request_time = now;
            uint8_t feature[41] = {model == DS4 ? 2 : 5};
            int n = ioctl(hid, HIDIOCGFEATURE(sizeof feature), feature);
            fprintf(stderr, "%s calibration status=%d\n", name, n);
        }
        if (!full && requested && !output && now - request_time > 350) {
            uint8_t data[BT_SIZE];
            enhance(model, data);
            if (write(hid, data, sizeof data) != sizeof data) perror("request enhanced reports");
            output = true;
        }
        if (pad < 0 || pose != full) {
            if (grab >= 0) close(grab);
            grab = -1;
            if (pad >= 0) close(pad);
            stop_mouse(&mouse);
            end_child(&registration);
            publisher = (struct publisher){0};
            stats = (struct pose_stats){0};
            if (!full) attitude = (struct attitude){0};
            pose = full;
            pad = create_gamepad(model, pose);
            if (pose && opt->mouse_package) start_mouse(&mouse, hid, pad, opt->mouse_package);
            next_grab = now + 400;
            registered = false;
            attempts = 0;
        }
        last_valid = now;
        if (launcher_edge(&ps, g.buttons) && launcher < 0) launcher = start_launcher();
        // PS is reserved by this service. Do not emit the wake-up press or
        // forward BUTTON_MODE to the current game during the task transition.
        g.buttons &= ~(1u << PS);
        if (publish(&publisher, &g, now)) {
            send_gamepad(pad, &publisher.last, pose);
            count_frame(&stats, &publisher.last, pose);
        }
        report_pose(&stats, stderr, name, pose, &g, now);
        if (mouse.pid > 0) {
            struct sample sample;
            if (decode(model, bt, packet, len, &sample)) queue_mouse(&mouse, &sample, now);
        }
        if (opt->grab && grab < 0 && now >= next_grab && attempts < 4) {
            if (!registered && registration <= 0) {
                registration = check_registration(hid, pad, mouse.pid > 0 ? mouse.channel : -1, model);
            }
            if (registration > 0) {
                int status;
                pid_t done = waitpid(registration, &status, WNOHANG);
                if (!done || (done < 0 && errno == EINTR)) continue;
                registered = done > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
                registration = -1;
            }
            if (registered) grab = grab_stock(name, info);
            next_grab = now + 600;
            if (grab >= 0) fprintf(stderr, "%s grabbed matching stock gamepad\n", name);
            else if (++attempts == 4) fprintf(stderr, "%s stock input left active\n", name);
        }
    }
    if (grab >= 0) close(grab);
    stop_mouse(&mouse);
    end_child(&registration);
    if (pad >= 0) close(pad);
    fprintf(stderr, "%s disconnected\n", name);
}

// Filter via sysfs before opening anything when possible. Older Android
// builds sometimes hide these nodes. The kernel identity check below is
// mandatory even if sysfs matched, and runs again before any write.
static bool possible_pad(const char *name) {
    char path[PATH_MAX], line[256];
    snprintf(path, sizeof path, "/sys/class/hidraw/%s/device/uevent", name);
    FILE *uevent = fopen(path, "r");
    if (!uevent) return true;
    bool possible = true;
    while (fgets(line, sizeof line, uevent)) {
        unsigned bus, vendor, product;
        if (sscanf(line, "HID_ID=%x:%x:%x", &bus, &vendor, &product) == 3) {
            possible = (bus == BUS_USB || bus == BUS_BLUETOOTH) && identify(vendor, product);
            break;
        }
    }
    fclose(uevent);
    return possible;
}

struct child { char name[32]; pid_t pid; };

static void discover(struct child *children, size_t count, const struct settings *opt) {
    DIR *dir = opendir("/dev");
    if (!dir) return;
    const pid_t parent = getpid();
    for (struct dirent *e; !stopped && (e = readdir(dir));) {
        if (!numbered(e->d_name, "hidraw")) continue;
        struct child *slot = NULL;
        for (size_t i = 0; i < count; ++i) {
            if (!children[i].pid) slot = &children[i];
            else if (!strcmp(children[i].name, e->d_name)) { slot = NULL; break; }
        }
        if (!slot || !possible_pad(e->d_name)) continue;
        char path[PATH_MAX];
        snprintf(path, sizeof path, "/dev/%s", e->d_name);
        int hid = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        if (hid < 0) continue;
        struct hidraw_devinfo info = {0};
        if (ioctl(hid, HIDIOCGRAWINFO, &info) ||
            (info.bustype != BUS_USB && info.bustype != BUS_BLUETOOTH) ||
            !identify(info.vendor, info.product)) {
            close(hid);
            continue;
        }
        enum model model = identify(info.vendor, info.product);
        if (opt->initialize && info.bustype == BUS_BLUETOOTH) {
            int rw = open(path, O_RDWR | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
            struct hidraw_devinfo verify = {0};
            if (rw < 0 || ioctl(rw, HIDIOCGRAWINFO, &verify) || verify.vendor != info.vendor ||
                verify.product != info.product || verify.bustype != info.bustype) {
                if (rw >= 0) close(rw);
                close(hid);
                continue;
            }
            close(hid);
            hid = rw;
        }
        if (flock(hid, LOCK_EX | LOCK_NB)) { close(hid); continue; }
        strcpy(slot->name, e->d_name);
        pid_t pid = fork();
        if (pid == 0) {
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent) _exit(1);
            closedir(dir);
            service_pad(hid, slot->name, &info, model, opt);
            close(hid);
            _exit(0);
        }
        if (pid > 0) {
            slot->pid = pid;
        } else perror("fork pad");
        close(hid);
    }
    closedir(dir);
}

int bridge_service(int argc, char **argv) {
    struct settings opt = {.initialize = true, .grab = true};
    for (int i = 2; i < argc; ++i) {
        if (!strcmp(argv[i], "--no-init")) opt.initialize = false;
        else if (!strcmp(argv[i], "--no-grab")) opt.grab = false;
        else if (!strcmp(argv[i], "--mouse") && i + 1 < argc) opt.mouse_package = argv[++i];
        else {
            fprintf(stderr, "Usage: padmouse --service [--no-init] [--no-grab] [--mouse PACKAGE]\n");
            return 1;
        }
    }
    struct child children[8] = {0};
    fprintf(stderr, "Watching Sony controllers (init=%d grab=%d mouse=%s)\n",
            opt.initialize, opt.grab, opt.mouse_package ? opt.mouse_package : "off");
    // Catch short-lived Bluetooth connections without continuously scanning /dev.
    int changes = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (changes >= 0 && inotify_add_watch(changes, "/dev", IN_CREATE | IN_MOVED_TO | IN_ATTRIB) < 0) {
        close(changes);
        changes = -1;
    }
    while (!stopped) {
        for (size_t i = 0; i < 8; ++i)
            if (children[i].pid && waitpid(children[i].pid, NULL, WNOHANG) == children[i].pid)
                children[i].pid = 0;
        discover(children, 8, &opt);
        struct pollfd p = {.fd = changes, .events = POLLIN};
        if (poll(&p, 1, changes >= 0 ? 900 : 250) > 0) {
            char update[4096];
            if (read(changes, update, sizeof update) < 0 && errno != EAGAIN) {
                close(changes);
                changes = -1;
            }
        }
    }
    if (changes >= 0) close(changes);
    for (size_t i = 0; i < 8; ++i)
        if (children[i].pid) kill(children[i].pid, SIGTERM);
    return 0;
}
