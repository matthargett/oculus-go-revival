// Lab only. PID 1 of the padsim kernel round trip: the part of the lab
// loader that padsim depends on, and nothing else of it.
//
// As root it opens the pool of uhid and uinput descriptors through a
// temporary node made from the sysfs device numbers and removes the node,
// as the loader's hook is designed to. It then removes the device nodes
// the kernel made as well, so that for the rest of the run no path leads
// to uhid or uinput and every device has to come from the inherited
// descriptors. The child that becomes padsim gives up root first: no
// groups, GID and UID 2000, no_new_privs, then exec.
//
// After that it plays a list of steps (steps/*.txt) as the operator would
// from a shell: it writes pad-mode by rename, prints pad-log, prints what
// evread saw, and talks to the hidraw nodes as root.
//
// Every line it prints starts with "@" and a kind: "@#" a step, "@|" a
// result, "@L" a pad-log line, "@V" a line of evread.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <grp.h>
#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <linux/hidraw.h>

enum { SHELL = 2000 };
#define DIRECTORY "/data/local/tmp/apptest"
#define EVENTS "/run/events"

static int pool[2][8];
static unsigned pool_count[2];
static pid_t padsim = -1;
static uint64_t mode_at;
static off_t events_read;

static void say(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *format, ...) {
    // Standard output is the kernel log (see main). One write is one
    // record there, and a record has to stay under the kernel's line limit.
    char line[900];
    va_list arguments;
    line[0] = '@';
    va_start(arguments, format);
    int size = 1 + vsnprintf(line + 1, sizeof line - 2, format, arguments);
    va_end(arguments);
    if (size > (int)sizeof line - 2) {
        size = sizeof line - 2;
        memcpy(line + size - 3, "...", 3);
    }
    if (line[size - 1] != '\n') line[size++] = '\n';
    if (write(1, line, (size_t)size) < 0) {}
}

static void die(const char *what) {
    say("| FATAL %s: %s", what, strerror(errno));
    sync();
    reboot(RB_POWER_OFF);
    _exit(1);
}

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

static void sleep_until(uint64_t us) {
    struct timespec t = {(time_t)(us / 1000000), (long)(us % 1000000) * 1000};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
}

static ssize_t slurp(const char *path, char *out, size_t room) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t total = 0, size;
    while ((size = read(fd, out + total, room - 1 - (size_t)total)) > 0) total += size;
    close(fd);
    out[total] = 0;
    return total;
}

// Prints a text file line by line behind a prefix, from `*from` on.
static void print_file(const char *path, const char *prefix, off_t *from) {
    static char buffer[1 << 16];
    char line[4096];
    size_t held = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        say("| %s: %s", path, strerror(errno));
        return;
    }
    if (from) lseek(fd, *from, SEEK_SET);
    ssize_t size;
    while ((size = read(fd, buffer, sizeof buffer)) > 0) {
        if (from) *from += size;
        for (ssize_t i = 0; i < size; i++) {
            if (buffer[i] != '\n' && held < sizeof line - 1) {
                line[held++] = buffer[i];
                continue;
            }
            line[held] = 0;
            say("%s%s", prefix, line);
            held = 0;
        }
    }
    if (held) {
        line[held] = 0;
        say("%s%s", prefix, line);
    }
    close(fd);
}

static uint32_t crc32(uint32_t crc, const uint8_t *data, size_t size) {
    crc = ~crc;
    for (size_t i = 0; i < size; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
    }
    return ~crc;
}

static size_t unhex(const char *text, uint8_t *out, size_t room) {
    size_t count = 0;
    while (text[0] && text[0] != ' ' && text[1] && count < room) {
        unsigned value;
        if (sscanf(text, "%2x", &value) != 1) break;
        out[count++] = (uint8_t)value;
        text += 2;
    }
    return count;
}

static void hex(char *out, const uint8_t *data, size_t size) {
    for (size_t i = 0; i < size; i++) sprintf(out + 2 * i, "%02x", data[i]);
    out[2 * size] = 0;
}

// The loader's way to a descriptor: device number from sysfs, a node that
// exists only for the opens.
static void open_pool(unsigned kind, const char *name, unsigned count) {
    char path[64], text[32];
    unsigned major_number, minor_number;
    snprintf(path, sizeof path, "/sys/class/misc/%s/dev", name);
    if (slurp(path, text, sizeof text) < 0 ||
        sscanf(text, "%u:%u", &major_number, &minor_number) != 2)
        die(path);
    if (mknod("/pool-node", S_IFCHR | 0600, makedev(major_number, minor_number)))
        die("mknod");
    for (unsigned i = 0; i < count; i++) {
        pool[kind][i] = open("/pool-node", O_RDWR);
        if (pool[kind][i] < 0) die("open pool");
    }
    pool_count[kind] = count;
    unlink("/pool-node");
    snprintf(path, sizeof path, "/dev/%s", name);
    int gone = unlink(path);
    say("| pool %s dev=%u:%u descriptors=%u first=%d node-removed=%s", name, major_number,
        minor_number, count, count ? pool[kind][0] : -1, gone ? strerror(errno) : "yes");
}

static void list(char *out, size_t room, unsigned kind) {
    size_t at = 0;
    out[0] = 0;
    for (unsigned i = 0; i < pool_count[kind]; i++)
        at += (size_t)snprintf(out + at, room - at, "%s%d", i ? "," : "", pool[kind][i]);
}

static void start_evread(void) {
    pid_t pid = fork();
    if (pid) return;
    execl("/evread", "evread", EVENTS, "/dev/input", (char *)NULL);
    _exit(127);
}

static void start_padsim(bool drop) {
    char uhid[64], uinput[64];
    char *arguments[10] = {"padsim"};
    unsigned count = 1;
    list(uhid, sizeof uhid, 0);
    list(uinput, sizeof uinput, 1);
    if (pool_count[0]) arguments[count++] = "--uhid", arguments[count++] = uhid;
    if (pool_count[1]) arguments[count++] = "--uinput", arguments[count++] = uinput;
    arguments[count++] = "--dir";
    arguments[count++] = DIRECTORY;
    padsim = fork();
    if (padsim < 0) die("fork");
    if (padsim) return;
    if (drop) {
        // The order that works: groups while still root, then group,
        // then user. Capabilities go with the UID.
        if (setgroups(0, NULL) || setgid(SHELL) || setuid(SHELL)) _exit(111);
        if (prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL)) _exit(112);
    }
    say("| launcher uid=%d gid=%d groups=%d no_new_privs=%d: exec padsim --uhid %s --uinput %s",
        (int)getuid(), (int)getgid(), getgroups(0, NULL),
        prctl(PR_GET_NO_NEW_PRIVS, 0UL, 0UL, 0UL, 0UL), uhid, uinput);
    execv("/padsim", arguments);
    _exit(113);
}

static void reap(void) {
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
        say("| child %s exited status=0x%04x", pid == padsim ? "padsim" : "other", status);
}

static void write_mode(const char *text) {
    int fd = open(DIRECTORY "/pad-mode.new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) die("pad-mode.new");
    if (dprintf(fd, "%s\n", text) < 0 || fchmod(fd, 0644)) die("pad-mode.new");
    close(fd);
    mode_at = now_us();
    if (rename(DIRECTORY "/pad-mode.new", DIRECTORY "/pad-mode")) die("rename");
}

static void show_status(void) {
    static const char *const wanted[] = {
        "Name:", "Uid:", "Gid:", "Groups:", "CapInh:", "CapPrm:", "CapEff:", "CapBnd:",
        "NoNewPrivs:", "Seccomp:",
    };
    char path[64], text[4096], target[128];
    snprintf(path, sizeof path, "/proc/%d/status", (int)padsim);
    if (slurp(path, text, sizeof text) < 0) {
        say("| %s: %s", path, strerror(errno));
        return;
    }
    char *place = NULL;
    for (char *line = strtok_r(text, "\n", &place); line; line = strtok_r(NULL, "\n", &place))
        for (unsigned i = 0; i < sizeof wanted / sizeof *wanted; i++)
            if (!strncmp(line, wanted[i], strlen(wanted[i]))) say("| status %s", line);
    for (int fd = 0; fd < 32; fd++) {
        snprintf(path, sizeof path, "/proc/%d/fd/%d", (int)padsim, fd);
        ssize_t size = readlink(path, target, sizeof target - 1);
        if (size < 0) continue;
        target[size] = 0;
        say("| fd %d -> %s", fd, target);
    }
}

static int compare(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void show_directory(const char *path) {
    char *names[256];
    unsigned count = 0;
    DIR *directory = opendir(path);
    if (!directory) {
        say("| ls %s: %s", path, strerror(errno));
        return;
    }
    for (struct dirent *entry; (entry = readdir(directory)) && count < 256;)
        if (entry->d_name[0] != '.') names[count++] = strdup(entry->d_name);
    closedir(directory);
    qsort(names, count, sizeof *names, compare);
    say("| ls %s: %u entries", path, count);
    for (unsigned i = 0; i < count; i++) {
        say("|   %s", names[i]);
        free(names[i]);
    }
}

static void each_match(const char *pattern, const char *text) {
    glob_t found;
    char content[1024];
    if (glob(pattern, 0, NULL, &found)) {
        say("| %s: no match", pattern);
        return;
    }
    for (size_t i = 0; i < found.gl_pathc; i++) {
        const char *path = found.gl_pathv[i];
        if (!text) {
            ssize_t size = slurp(path, content, sizeof content);
            while (size > 0 && content[size - 1] == '\n') content[--size] = 0;
            say("| cat %s: %s", path, size < 0 ? strerror(errno) : content);
            continue;
        }
        int fd = open(path, O_WRONLY | O_CLOEXEC);
        ssize_t wrote = fd < 0 ? -1 : write(fd, text, strlen(text));
        say("| write %s <- %s: %s", path, text, wrote < 0 ? strerror(errno) : "ok");
        if (fd >= 0) close(fd);
    }
    globfree(&found);
}

// The hidraw node of the pad in `slot`, found by the phys string that
// padsim gives it. Root opens it; padsim could not.
static int open_hidraw(unsigned slot, char *node, size_t room) {
    char path[96], text[1024], want[48];
    snprintf(want, sizeof want, "HID_PHYS=pacific-padsim/%u\n", slot);
    for (unsigned n = 0; n < 32; n++) {
        snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%u/device/uevent", n);
        if (slurp(path, text, sizeof text) < 0 || !strstr(text, want)) continue;
        snprintf(node, room, "hidraw%u", n);
        snprintf(path, sizeof path, "/dev/hidraw%u", n);
        return open(path, O_RDWR | O_CLOEXEC);
    }
    snprintf(node, room, "none");
    errno = ENOENT;
    return -1;
}

static void list_hidraw(void) {
    char path[96], text[1024], link[256];
    static uint8_t fixed[4096];
    unsigned count = 0;
    for (unsigned n = 0; n < 32; n++) {
        snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%u/device/uevent", n);
        if (slurp(path, text, sizeof text) < 0) continue;
        count++;
        snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%u/device/driver", n);
        ssize_t size = readlink(path, link, sizeof link - 1);
        link[size < 0 ? 0 : size] = 0;
        say("| hidraw%u driver=%s", n, size < 0 ? "none" : strrchr(link, '/') + 1);
        char *place = NULL;
        for (char *line = strtok_r(text, "\n", &place); line; line = strtok_r(NULL, "\n", &place))
            if (strncmp(line, "DRIVER=", 7) && strncmp(line, "MODALIAS=", 9))
                say("|   %s", line);
        // hidraw hands out the descriptor the device gave; sysfs has the
        // one the driver parsed. They differ when a driver rewrites it.
        snprintf(path, sizeof path, "/dev/hidraw%u", n);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        struct hidraw_report_descriptor descriptor = {0};
        int length = 0;
        if (fd >= 0 && !ioctl(fd, HIDIOCGRDESCSIZE, &length)) {
            descriptor.size = (uint32_t)length;
            ioctl(fd, HIDIOCGRDESC, &descriptor);
        }
        if (fd >= 0) close(fd);
        snprintf(path, sizeof path, "/sys/class/hidraw/hidraw%u/device/report_descriptor", n);
        int sysfs = open(path, O_RDONLY | O_CLOEXEC);
        ssize_t parsed = sysfs < 0 ? -1 : read(sysfs, fixed, sizeof fixed);
        if (sysfs >= 0) close(sysfs);
        say("|   descriptor device=%d bytes crc32=%08x parsed=%zd bytes crc32=%08x", length,
            crc32(0, descriptor.value, (size_t)length), parsed,
            parsed < 0 ? 0 : crc32(0, fixed, (size_t)parsed));
    }
    say("| hidraw nodes: %u", count);
}

static void hidraw(const char *verb, unsigned slot, const char *rest) {
    char node[16], text[1024];
    uint8_t data[512];
    int fd = open_hidraw(slot, node, sizeof node);
    if (fd < 0) {
        say("| %s slot=%u %s: %s", verb, slot, node, strerror(errno));
        return;
    }
    uint64_t start = now_us();
    if (!strcmp(verb, "hidraw-out") || !strcmp(verb, "hidraw-set")) {
        // "crc=<seed>" appends the checksum a Bluetooth Sony pad expects:
        // CRC-32 over the seed byte and the report.
        // "size=<n>" pads the bytes with zeros to that length.
        unsigned seed = 0, padded = 0;
        const char *option = strstr(rest, " size=");
        size_t size = unhex(rest, data, sizeof data - 4);
        if (option && sscanf(option, " size=%u", &padded) == 1 && padded <= sizeof data - 4) {
            if (padded > size) memset(data + size, 0, padded - size);
            size = padded;
        }
        option = strstr(rest, " crc=");
        if (option && sscanf(option, " crc=%x", &seed) == 1) {
            uint8_t head = (uint8_t)seed;
            uint32_t crc = crc32(crc32(0, &head, 1), data, size);
            for (int i = 0; i < 4; i++) data[size++] = (uint8_t)(crc >> (8 * i));
        }
        long result = verb[7] == 'o' ? write(fd, data, size)
                                     : ioctl(fd, HIDIOCSFEATURE(size), data);
        int error = errno;
        say("| %s slot=%u %s id=0x%02x size=%zu result=%ld%s%s ms=%llu", verb, slot, node,
            data[0], size, result, result < 0 ? " error=" : "",
            result < 0 ? strerror(error) : "", (unsigned long long)(now_us() - start) / 1000);
    } else if (!strcmp(verb, "hidraw-get")) {
        unsigned id = 0, size = 0;
        sscanf(rest, "%x %u", &id, &size);
        if (size > sizeof data) size = sizeof data;
        memset(data, 0, sizeof data);
        data[0] = (uint8_t)id;
        int result = ioctl(fd, HIDIOCGFEATURE(size), data);
        int error = errno;
        hex(text, data, result > 0 ? (size_t)result : 0);
        say("| %s slot=%u %s id=0x%02x size=%u result=%d%s%s ms=%llu hex=%s", verb, slot, node,
            id, size, result, result < 0 ? " error=" : "", result < 0 ? strerror(error) : "",
            (unsigned long long)(now_us() - start) / 1000, text);
    } else if (!strcmp(verb, "hidraw-read")) {
        // What a raw reader gets: whole reports, also the parts that no
        // driver decodes. Reports queued before now are skipped.
        unsigned count = 1;
        sscanf(rest, "%u", &count);
        fcntl(fd, F_SETFL, O_NONBLOCK);
        while (read(fd, data, sizeof data) > 0) {}
        for (unsigned i = 0; i < count; i++) {
            struct pollfd wait = {.fd = fd, .events = POLLIN};
            if (poll(&wait, 1, 1000) <= 0) {
                say("| %s slot=%u %s: no report within 1000 ms", verb, slot, node);
                break;
            }
            ssize_t size = read(fd, data, sizeof data);
            if (size < 0) {
                say("| %s slot=%u %s: %s", verb, slot, node, strerror(errno));
                break;
            }
            hex(text, data, (size_t)size);
            say("| %s slot=%u %s size=%zd hex=%s", verb, slot, node, size, text);
        }
    }
    close(fd);
}

static void run_step(char *line) {
    char verb[32] = "";
    int used = 0;
    sscanf(line, "%31s %n", verb, &used);
    char *rest = line + used;
    uint64_t now = now_us();
    reap();
    say("# %llu.%03llu +%llu %s", (unsigned long long)now / 1000000,
        (unsigned long long)now / 1000 % 1000,
        (unsigned long long)(mode_at ? (now - mode_at) / 1000 : 0), line);
    if (!strcmp(verb, "pool")) {
        unsigned uhid = 0, uinput = 0;
        sscanf(rest, "%u %u", &uhid, &uinput);
        if (uhid > 8 || uinput > 8) die("pool size");
        open_pool(0, "uhid", uhid);
        open_pool(1, "uinput", uinput);
    } else if (!strcmp(verb, "padsim")) {
        start_padsim(!strcmp(rest, "dropped"));
        // Its one start line goes to the console by itself.
        sleep_until(now_us() + 500000);
        reap();
    } else if (!strcmp(verb, "mode")) {
        write_mode(rest);
    } else if (!strcmp(verb, "wait")) {
        sleep_until(now + strtoull(rest, NULL, 10) * 1000);
    } else if (!strcmp(verb, "at")) {
        // Milliseconds after the last mode was written.
        sleep_until(mode_at + strtoull(rest, NULL, 10) * 1000);
    } else if (!strcmp(verb, "log")) {
        print_file(DIRECTORY "/pad-log", "L ", NULL);
    } else if (!strcmp(verb, "events")) {
        print_file(EVENTS, "V ", &events_read);
    } else if (!strcmp(verb, "status")) {
        show_status();
    } else if (!strcmp(verb, "signal")) {
        // An orderly stop seen from outside: how padsim ends and how long
        // it takes. The pads it had must be gone when it has ended.
        int number = atoi(rest), status = 0;
        pid_t ended = 0;
        if (kill(padsim, number)) say("| signal %d: %s", number, strerror(errno));
        while (!(ended = waitpid(padsim, &status, WNOHANG)) && now_us() - now < 3000000)
            sleep_until(now_us() + 10000);
        if (ended == padsim)
            say("| signal %d: padsim exited status=0x%04x ms=%llu", number, status,
                (unsigned long long)(now_us() - now) / 1000);
        else
            say("| signal %d: padsim has not exited after 3000 ms", number);
    } else if (!strcmp(verb, "ls")) {
        show_directory(rest);
    } else if (!strcmp(verb, "cat")) {
        each_match(rest, NULL);
    } else if (!strcmp(verb, "write")) {
        char *text = strchr(rest, ' ');
        if (text) *text++ = 0;
        each_match(rest, text ? text : "");
    } else if (!strcmp(verb, "hidraw-list")) {
        list_hidraw();
    } else if (!strncmp(verb, "hidraw-", 7)) {
        unsigned slot = 0;
        int skip = 0;
        sscanf(rest, "%u %n", &slot, &skip);
        hidraw(verb, slot, rest + skip);
    } else {
        say("| unknown step");
    }
}

int main(void) {
    static char text[1 << 16];
    char path[96];
    mkdir("/dev", 0755);
    mkdir("/proc", 0555);
    mkdir("/sys", 0555);
    mkdir("/run", 0755);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    // This kernel's PL011 driver never binds on the virt board (its probe
    // is deferred for good), so there is no console device and PID 1
    // starts without descriptors. The early console still prints the
    // kernel log, so that is where every line of the run goes, padsim's
    // start line included. Descriptors 0 to 2 are filled before the pool
    // is opened: padsim takes pool descriptors only above 2.
    if (open("/dev/null", O_RDONLY) != 0 || open("/dev/kmsg", O_WRONLY) != 1 || dup(1) != 2)
        _exit(1);
    // evread watches this directory from the start; the kernel makes it
    // only with the first input device.
    mkdir("/dev/input", 0755);
    // The steering directory belongs to the shell user on the device.
    mkdir("/data", 0755);
    mkdir("/data/local", 0755);
    mkdir("/data/local/tmp", 0771);
    mkdir(DIRECTORY, 0755);
    if (chown("/data/local/tmp", SHELL, SHELL) || chown(DIRECTORY, SHELL, SHELL)) die("chown");

    const char *steps = getenv("steps");
    snprintf(path, sizeof path, "/steps/%s.txt", steps ? steps : "main");
    if (slurp(path, text, sizeof text) < 0) die(path);
    say("# padsim round trip: %s", path);
    if (slurp("/proc/version", path, sizeof path) > 0) {
        path[strcspn(path, "\n")] = 0;
        say("| %s", path);
    }
    start_evread();
    char *save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line == ' ') line++;
        if (*line && *line != '#') run_step(line);
    }
    reap();
    say("# done");
    sync();
    reboot(RB_POWER_OFF);
    return 1;
}
