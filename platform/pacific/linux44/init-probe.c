// SPDX-License-Identifier: GPL-2.0-only
// One-shot ARM64 init. No shell, storage or USB gadget.
#include <asm/unistd.h>
#include <linux/reboot.h>
#include <linux/utsname.h>

static long call(long nr, long a, long b, long c, long d)
{
	register long x8 __asm__("x8") = nr;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = 0;

	__asm__ volatile("svc #0" : "+r"(x0)
		: "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4) : "memory", "cc");
	return x0;
}

static void log_line(long fd, const char *message)
{
	long len = 0;
	while (message[len])
		++len;
	call(__NR_write, fd, (long)message, len, 0);
}

static int equal(const char *a, const char *b)
{
	while (*a && *a == *b) {
		++a;
		++b;
	}
	return *a == *b;
}

static void pause_two_seconds(void)
{
	const long ts[] = {2, 0};
	call(__NR_nanosleep, (long)ts, 0, 0, 0);
}

#if CHECK_FB
static void inspect(long log, const char *path)
{
	char text[80];
	long fd = call(__NR_openat, -100, (long)path, 0, 0);
	long n = fd < 0 ? -1 : call(__NR_read, fd, (long)text, sizeof(text) - 1, 0);

	log_line(log, path);
	if (n > 0) {
		text[n] = 0;
		log_line(log, text);
	} else {
		log_line(log, "pacific-probe: attribute unavailable");
	}
	if (fd >= 0)
		call(__NR_close, fd, 0, 0, 0);
}
#endif

#ifdef LAB_SECONDS
// Static Bionic needs /proc and valid standard descriptors during startup.
// Supervise it from the same freestanding init used for isolated boots.
static void launch(long fd)
{
    static char *const args[] = {"/lab", 0};
    static char *const env[] = {0};
    long status = 0;
    const long tick[] = {0, 100000000};
    if (fd < 0 || call(__NR_mount, (long)"proc", (long)"/proc", (long)"proc", 14) ||
            call(__NR_mount, (long)"sysfs", (long)"/sys", (long)"sysfs", 14)) {
        log_line(fd, "<3>pacific-lab: pseudo-filesystem setup failed\n");
        return;
    }
    long pid = call(__NR_clone, 17, 0, 0, 0);
    if (!pid) {
        for (long i=0;i<3;i++)
            if (fd != i) call(__NR_dup3, fd, i, 0, 0);
        call(__NR_execve, (long)args[0], (long)args, (long)env, 0);
        call(__NR_exit, 126, 0, 0, 0);
        for (;;) {}
    }
    if (pid < 0) return;
    for (int i=0;i<LAB_SECONDS*10;i++) {
        if (call(__NR_wait4, pid, (long)&status, 1, 0) == pid) {
            log_line(fd, status ? "<3>pacific-lab: child failure\n" :
                                  "<4>pacific-lab: return to Android\n");
            return;
        }
        call(__NR_nanosleep, (long)tick, 0, 0, 0);
    }
    log_line(fd, "<3>pacific-lab: supervisor timeout\n");
    call(__NR_kill, pid, 9, 0, 0);
}
#endif

__attribute__((noreturn)) void _start(void)
{
	static struct new_utsname info;
	static const char normal[] = "reboot";
	long fd = call(__NR_openat, -100, (long)"/dev/kmsg", 1, 0);
	int ok = call(__NR_getpid, 0, 0, 0, 0) == 1 &&
		 call(__NR_uname, (long)&info, 0, 0, 0) == 0 &&
		 equal(info.release, "4.4.302-pacific") &&
		 equal(info.machine, "aarch64");

	log_line(fd, ok ? "<4>pacific-probe: PID1 4.4.302-pacific aarch64 OK\n"
			: "<3>pacific-probe: unexpected kernel or PID\n");
	pause_two_seconds();
#ifdef LINEAGE_SECONDS
    if (ok) {
        // Keep an independent deadline even if Android fails to bring up
        // properties, logd, service manager or USB. No storage is active.
        long child = call(__NR_clone, 17, 0, 0, 0);
        if (!child) {
            for (int i = 0; i < LINEAGE_SECONDS/2; i++) {
                pause_two_seconds();
#if RETURN_MARKER
                // Authenticated ADB can shorten this RAM test, never extend it.
                if (!call(__NR_faccessat, -100, (long)"/data/local/tmp/end-pacific-run", 0, 0)) break;
#endif
            }
            log_line(fd, "<4>pacific-lineage: return to Android\n");
        } else if (child > 0) {
            static char *const args[] = {"/init", 0};
            static char *const env[] = {"PATH=/system/bin", "ANDROID_ROOT=/system", 0};
            log_line(fd, "<4>pacific-lineage: starting Android init\n");
            if (fd >= 0) call(__NR_close, fd, 0, 0, 0);
            call(__NR_execve, (long)args[0], (long)args, (long)env, 0);
        }
    }
#elif defined(LAB_SECONDS)
    if (ok) launch(fd);
#elif CHECK_FB
	// Read sysfs only. No device node is opened and panel state is not set.
	if (ok && !call(__NR_mount, (long)"sysfs", (long)"/sys",
			  (long)"sysfs", 15)) { // read-only, nosuid, nodev, noexec
		inspect(fd, "/sys/class/graphics/fb0/name");
		inspect(fd, "/sys/class/graphics/fb0/virtual_size");
		inspect(fd, "/sys/class/graphics/fb0/bits_per_pixel");
		inspect(fd, "/sys/class/graphics/fb0/dynamic_fps");
		inspect(fd, "/sys/class/graphics/fb0/msm_fb_duty_cycle");
	} else if (ok) {
		log_line(fd, "<3>pacific-probe: sysfs mount failed");
	}
#endif
	// A second LK restart can erase ramoops. Go straight back to Android.
	call(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
	     LINUX_REBOOT_CMD_RESTART2, (long)normal);
	log_line(fd, "<3>pacific-probe: restart2 failed\n");
	call(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
	     LINUX_REBOOT_CMD_RESTART, 0);
	for (;;)
		pause_two_seconds();
}
