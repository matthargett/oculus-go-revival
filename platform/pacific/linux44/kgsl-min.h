// SPDX-License-Identifier: GPL-2.0-only
// Single RAM-boot experiment. Do not change clock ceilings or power limits.
#pragma once
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define GPU_DIR "/sys/class/kgsl/kgsl-3d0"
#define GPU_MIN GPU_DIR "/min_pwrlevel"

#if TEST_KGSL_AHB
#define GPU_TRIAL_HZ 315000000
#else
#define GPU_TRIAL_HZ 510000000
#endif

static int gpu_level(const char *freqs, int old)
{
    int target = -1, count = 0;
    long previous = 1000000000;
    for (;;) {
        char *end;
        long hz = strtol(freqs, &end, 10);
        if (freqs == end)
            break;
        if (hz <= 0 || hz >= previous || count >= 32)
            return -1;
        if (hz == GPU_TRIAL_HZ)
            target = count;
        previous = hz;
        freqs = end;
        ++count;
    }
    if (freqs[strspn(freqs, " \t\r\n")] || target <= 0 || old <= target || old >= count)
        return -1;
    return target;
}

static int gpu_text(const char *file, char *value, size_t size)
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, value, size - 1);
    close(fd);
    if (n <= 0 || (size_t)n >= size - 1)
        return 0;
    value[n] = 0;
    value[strcspn(value, "\r\n")] = 0;
    return 1;
}

static int gpu_value(const char *file)
{
    char value[64], *end;
    if (!gpu_text(file, value, sizeof(value)))
        return -1;
    long n = strtol(value, &end, 10);
    return end == value || *end || n < 0 || n > 1000000 ? -1 : (int)n;
}

static int gpu_matches(const char *path, const char *expected)
{
    char data[96];
    return gpu_text(path, data, sizeof(data)) && !strcmp(data, expected);
}

static int gpu_set_min(int level)
{
    int fd = open(GPU_MIN, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return 0;
    char value[32];
    int n = snprintf(value, sizeof(value), "%d\n", level);
    ssize_t wrote = write(fd, value, n);
    close(fd);
    return wrote == n && gpu_value(GPU_MIN) == level;
}

static int gpu_tsens(void)
{
    DIR *dir = opendir("/sys/class/thermal");
    if (!dir)
        return -1;
    int high = -1;
    struct dirent *e;
    while ((e = readdir(dir))) {
        char path[384], type[96];
        if (strncmp(e->d_name, "thermal_zone", 12))
            continue;
        snprintf(path, sizeof(path), "/sys/class/thermal/%s/type", e->d_name);
        if (!gpu_text(path, type, sizeof(type)) || strncmp(type, "tsens_tz", 8))
            continue;
        snprintf(path, sizeof(path), "/sys/class/thermal/%s/temp", e->d_name);
        int t = gpu_value(path);
        if (t <= 0) {
            high = -1;
            break;
        }
        if (t > high)
            high = t;
    }
    closedir(dir);
    return high;
}

static int gpu_bcl_ok(void)
{
    DIR *dir = opendir("/sys/devices/soc");
    if (!dir)
        return 0;
    struct dirent *e;
    int ok = 0;
    while ((e = readdir(dir))) {
        if (!strstr(e->d_name, "bcl"))
            continue;
        char path[384];
        snprintf(path, sizeof(path), "/sys/devices/soc/%s/type", e->d_name);
        if (!gpu_matches(path, "bcl_peripheral"))
            continue;
        snprintf(path, sizeof(path), "/sys/devices/soc/%s/mode", e->d_name);
#if TEST_KGSL_AHB
        if (!gpu_matches(path, "enabled")) {
            char mode[96] = "?";
            gpu_text(path, mode, sizeof(mode));
            logmsg("GPU trial guard=bcl-mode mode=%s\n", mode);
            break;
        }
        snprintf(path, sizeof(path), "/sys/devices/soc/%s/hotplug_status", e->d_name);
        int mask = gpu_value(path);
        ok = mask == 0;
        if (!ok)
            logmsg("GPU trial guard=bcl-hotplug mask=%d\n", mask);
#else
        if (!gpu_matches(path, "enabled"))
            break;
        snprintf(path, sizeof(path), "/sys/devices/soc/%s/hotplug_status", e->d_name);
        ok = gpu_value(path) == 0;
#endif
        break;
    }
    closedir(dir);
    return ok;
}

static time_t gpu_uptime(void)
{
    struct timespec now;
    return clock_gettime(CLOCK_BOOTTIME, &now) ? -1 : now.tv_sec;
}

static int gpu_ready(void)
{
    int temp = gpu_tsens();
#if TEST_KGSL_AHB
    if (temp <= 0 || temp >= 760) {
        logmsg("GPU trial guard=tsens value=%d\n", temp);
        return 0;
    }
    if (!gpu_bcl_ok()) {
        logmsg("GPU trial guard=bcl ok=0\n");
        return 0;
    }
    char online[96] = "?";
    if (!gpu_text("/sys/devices/system/cpu/online", online, sizeof(online)) || strcmp(online, "0-3")) {
        logmsg("GPU trial guard=online value=%s\n", online);
        return 0;
    }
    int thermal = gpu_value(GPU_DIR "/thermal_pwrlevel");
    int max = gpu_value(GPU_DIR "/max_pwrlevel");
    if (thermal != 0 || max != 0) {
        logmsg("GPU trial guard=levels thermal=%d max=%d\n", thermal, max);
        return 0;
    }
    return 1;
#else
    return temp > 0 && temp < 760 && gpu_bcl_ok() &&
           gpu_matches("/sys/devices/system/cpu/online", "0-3") &&
           gpu_value(GPU_DIR "/thermal_pwrlevel") == 0 &&
           gpu_value(GPU_DIR "/max_pwrlevel") == 0;
#endif
}

static void pacific_gpu_trial(void)
{
    struct utsname name;
    if (getuid() || uname(&name) || strcmp(name.release, "4.4.302-pacific") ||
        !access("/dev/block/bootdevice", F_OK) || errno != ENOENT || fork() != 0)
        return;

    time_t now;
#if TEST_KGSL_AHB
    // Wait for the shell test in this RAM boot. Missing markers never
    // permit an unbounded trial. Shutdown also works without a shell.
    const char *start = "/data/local/tmp/apptest/gpu315-start";
    const char *stop = "/data/local/tmp/apptest/gpu315-stop";
    while ((now = gpu_uptime()) >= 0 && now < 125)
        sleep(1);
    while ((now = gpu_uptime()) >= 125 && now < 166 && access(start, F_OK) != 0)
        usleep(100000);
#else
    while ((now = gpu_uptime()) >= 0 && now < 158)
        sleep(1);
#endif
    char values[512];
    int old = gpu_value(GPU_MIN);
    int target = gpu_text(GPU_DIR "/gpu_available_frequencies", values, sizeof(values))
                 ? gpu_level(values, old) : -1;
#if TEST_KGSL_AHB
    int started = access(start, F_OK) == 0;
    int stopped = access(stop, F_OK) == 0 || errno != ENOENT;
    if (now < 125 || now >= 166 || !started || stopped || target < 0 || !gpu_ready()) {
        logmsg("GPU trial skipped uptime=%ld previous=%d target=%d start=%d stop=%d\n",
               (long)now, old, target, started, stopped);
        _exit(0);
    }
#else
    if (now < 158 || now >= 161 || target < 0 || !gpu_ready()) {
        logmsg("GPU trial skipped uptime=%ld previous=%d target=%d tsens=%d bcl=%d\n",
               (long)now, old, target, gpu_tsens(), gpu_bcl_ok());
        _exit(0);
    }
#endif
    int applied = gpu_set_min(target);
    logmsg("GPU trial applied=%d previous=%d target=%d\n", applied, old, target);
#if TEST_KGSL_AHB
    const char *reason = "apply";
    while (applied) {
        now = gpu_uptime();
        if (now < 125 || now >= 223) {
            reason = now < 125 ? "clock" : "deadline";
            break;
        }
        if (access(stop, F_OK) == 0) {
            reason = "stop";
            break;
        }
        if (errno != ENOENT) {
            logmsg("GPU trial guard=sentinel errno=%d\n", errno);
            reason = "sentinel";
            break;
        }
        if (!gpu_ready()) {
            reason = "guard";
            break;
        }
        int current = gpu_value(GPU_MIN);
        if (current != target) {
            logmsg("GPU trial guard=minimum value=%d expected=%d\n", current, target);
            reason = "minimum";
            break;
        }
        char clock[64] = "?";
        gpu_text(GPU_DIR "/gpuclk", clock, sizeof(clock));
        logmsg("GPU trial sample uptime=%ld hz=%s min=%d max=%d thermal=%d tsens=%d\n",
               (long)now, clock, gpu_value(GPU_MIN),
               gpu_value(GPU_DIR "/max_pwrlevel"), gpu_value(GPU_DIR "/thermal_pwrlevel"), gpu_tsens());
        usleep(250000);
    }
    int restored = gpu_set_min(old);
    for (int attempt = 0; !restored && attempt < 3; ++attempt) {
        usleep(50000);
        restored = gpu_set_min(old);
    }
    logmsg("GPU trial restored=%d uptime=%ld min=%d reason=%s\n",
           restored, (long)now, gpu_value(GPU_MIN), reason);
#else
    while (applied && (now = gpu_uptime()) >= 158 && now < 292 && gpu_ready()) {
        if (gpu_value(GPU_MIN) != target)
            break;
        usleep(500000);
    }
    int restored = gpu_set_min(old);
    logmsg("GPU trial restored=%d uptime=%ld\n", restored, (long)now);
#endif
    _exit(0);
}
