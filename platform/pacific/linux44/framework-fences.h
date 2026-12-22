// SPDX-License-Identifier: GPL-2.0-only
// One owner of tracefs on the temporary guest. Only the bounded report
// becomes readable to shell. The trigger is never opened as a file.
#if !TEST_ACTIVITIES || !TEST_COMPOSER || TEST_DISPLAY_PROFILE
#error Select the activity guest without a competing trace reader
#endif
static int pulse_write(int dir, const char *file, const char *val) {
    int fd = openat(dir, file, O_WRONLY | O_TRUNC | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return -1;
    ssize_t r = write(fd, val, strlen(val));
    close(fd);
    return r == (ssize_t)strlen(val) ? 0 : -1;
}
#if TEST_PACIFIC_SF_KGSL && !TEST_PACIFIC_SF_LEADER
#error KGSL batch capture requires the leader trace
#endif
#if TEST_PACIFIC_SF_LEADER
#include "sf-pulse.h"
#endif
#if TEST_WEBXR_WAKE_IDLE
#include "wake-idle/wake-idle.h"
#endif
static void pulse(void) {
    pid_t child = fork();
    if (child < 0)
        logmsg("pulse fork failed: %d\n", errno);
    if (child)
        return;
    const char *mount_at = "/sys/kernel/tracing";
    if (mount("tracefs", mount_at, "tracefs", MS_NODEV | MS_NOSUID | MS_NOEXEC, "mode=0700")) {
        logmsg("pulse mount %d\n", errno);
        _exit(1);
    }
    int dir = open(mount_at, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0)
        _exit(1);
    int out = open("/data/pacific-pulse", O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (out < 0 || fchown(out, 0, 2000) || fchmod(out, 0640))
        _exit(1);
    if (pulse_write(dir, "tracing_on", "0") || pulse_write(dir, "buffer_size_kb", "768"))
        _exit(2);
    pulse_write(dir, "trace_clock", "mono");
    const char *ev[] = {"thermal/bcl_sw_mitigation_event",
                        "thermal/bcl_sw_mitigation",
                        "thermal/bcl_hw_state_event",
                        "thermal/bcl_hw_mitigation_event",
                        "thermal/bcl_hw_mitigation",
                        "thermal/bcl_hw_sensor_reading",
                        "thermal/thermal_pre_core_offline",
                        "thermal/thermal_post_core_offline",
                        "thermal/thermal_post_core_online",
                        "thermal/thermal_pre_frequency_mit",
                        "sched/sched_cpu_hotplug",
#if TEST_PACIFIC_FENCE_CPU || TEST_PACIFIC_SF_LEADER
                        "power/cpu_frequency",
#endif
                        "power/cpu_frequency_limits",
                        NULL};
    const char *gpu[] = {"kgsl/adreno_cmdbatch_queued",
                         "kgsl/adreno_cmdbatch_submitted",
                         "kgsl/adreno_cmdbatch_retired",
#if !TEST_PACIFIC_SF_KGSL
                         "kgsl/syncpoint_fence",
                         "kgsl/syncpoint_fence_expire",
                         "fence/fence_wait_start",
                         "fence/fence_wait_end",
                         "fence/fence_signaled",
                         "sync/sync_wait",
#endif
                         NULL};
    int fd = openat(dir, "trace_pipe", O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        _exit(3);
    // Enable power events for the boot. High-rate GPU events are opt-in.
    int active = -1, bytes = 0;
#if TEST_PACIFIC_SF_LEADER
    struct sf_pulse_state sf = {0};
#endif
    for (int i = 0; i < 3900; i++) {
#if TEST_WEBXR_WAKE_IDLE
        wi_control(out, 0);
#endif
#if TEST_PACIFIC_SF_KGSL
        int want = access("/data/local/tmp/apptest/warp-deadline-enabled", F_OK) == 0;
#else
        int want = access("/data/local/tmp/apptest/trace-gpu", F_OK) == 0;
#endif
#if TEST_PACIFIC_SF_LEADER
        if (sf_pulse_toggle(dir, out, &sf, want))
            goto done;
#endif
        if (active != want) {
            for (const char **el = active < 0 ? ev : gpu; *el; el++) {
                char path[128];
                snprintf(path, sizeof path, "events/%s/enable", *el);
                if (pulse_write(dir, path, active < 0 || want ? "1" : "0"))
                    dprintf(out, "unavailable %s\n", *el);
            }
            if (active < 0) {
                pulse_write(dir, "tracing_on", "1");
                active = 0;
            } else
                active = want;
            dprintf(out, "gpu=%d\n", active);
        }
        char buf[4096];
        for (int k = 0; k < 128; k++) {
            ssize_t n = read(fd, buf, sizeof buf);
            if (n <= 0)
                break;
            const char *data = buf;
#if TEST_PACIFIC_SF_LEADER
            char compact[8192];
#if TEST_PACIFIC_SF_KGSL
            {
#else
            if (sf.pid) {
#endif
                n = sf_pulse_filter(&sf, buf, (size_t)n, compact, sizeof compact);
                if (n < 0) {
                    dprintf(out, "sf=malformed\n");
                    goto done;
                }
                data = compact;
            }
#endif
            if (n > 24 * 1024 * 1024 - 4096 - bytes) {
                dprintf(out, "trace=full\n");
                goto done;
            }
            bytes += n;
            if (n && write(out, data, (size_t)n) != n)
                goto done;
        }
        usleep(100000);
    }
done:
#if TEST_WEBXR_WAKE_IDLE
    wi_control(out, 1);
#endif
    pulse_write(dir, "tracing_on", "0");
    pulse_write(dir, "events/enable", "0");
    _exit(0);
}
