/*
 * /sbin/faxinit: PID 1 of the facsimile root filesystem (static binary).
 *
 * Kernel command line:
 *   fax.mode=train|measure|dry
 *                            train: reset the PGO counters, run everything,
 *                            write the raw profile to the spare virtio disk.
 *                            measure: run the frame loop with kernel-only
 *                            instruction counters around a fixed frame window.
 *                            dry: the training sequence on a kernel without PGO.
 *   fax.frames=N             frames inside the window (default 300)
 *   fax.warm=N               frames before the window (default 30)
 *   fax.null=0|1             Monado null compositor (default 1)
 *   fax.hello=SECONDS        train only: also run hello_xr for this long
 *   fax.and=ARGS             argument for /fax/andtests ("train", "measure", "none")
 *   fax.strace=1             dry only: run the service and the client under
 *                            "strace -f -c" and print the syscall histograms
 *
 * Output goes to the kernel log (the PL011 never binds on this kernel under
 * QEMU, earlycon + keep_bootcon prints the log). RESULT lines have the format
 * of bench.c so that tools/qtab.py reads them.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static int perf_k = -1, perf_u = -1;
static char mode[32] = "train", andarg[32] = "";
static long frames = 300, warm = 30, use_null = 1, hello_s = 0, use_strace = 0;

static char *const child_env[] = {
	"PATH=/usr/bin:/bin:/usr/sbin:/sbin:/fax",
	"HOME=/tmp/home",
	/* these two are update-alternatives links in Debian; no maintainer script has run in this root */
	"LD_LIBRARY_PATH=/usr/lib/aarch64-linux-gnu/lapack:/usr/lib/aarch64-linux-gnu/blas",
	"XDG_RUNTIME_DIR=/run/xdg",
	"XDG_CACHE_HOME=/tmp/cache",
	"XDG_CONFIG_HOME=/tmp/config",
	"VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json",
	"XR_RUNTIME_JSON=/usr/share/openxr/1/openxr_monado.json",
	"XRT_NO_STDIN=1",
	"SIMULATED_ENABLE=1",
	"XRT_COMPOSITOR_NULL=1", /* must stay last: dropped when fax.null=0 */
	NULL,
};
static char *envbuf[16];

static void say(const char *fmt, ...)
{
	char buf[900];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 2)
		n = sizeof(buf) - 2;
	if (n > 0 && buf[n - 1] != '\n')
		buf[n++] = '\n';
	if (write(1, buf, n) < 0) {
	}
}

static void poweroff(void)
{
	sync();
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
}

static void die(const char *what)
{
	say("FAXINIT FAIL %s errno=%d", what, errno);
	poweroff();
}

static uint64_t now(void)
{
	struct timespec ts;

	syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void msleep(long ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	nanosleep(&ts, NULL);
}

static int perf_open(int excl_user, int excl_kernel)
{
	struct perf_event_attr a;

	memset(&a, 0, sizeof(a));
	a.type = PERF_TYPE_HARDWARE;
	a.size = sizeof(a);
	a.config = PERF_COUNT_HW_INSTRUCTIONS;
	a.exclude_user = excl_user;
	a.exclude_kernel = excl_kernel;
	a.exclude_hv = 1;
	a.inherit = 1; /* children forked after this point are counted too */
	return syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}

static uint64_t perf_read(int fd)
{
	uint64_t v = 0;

	if (fd < 0 || read(fd, &v, sizeof(v)) != sizeof(v))
		return 0;
	return v;
}

struct meas {
	uint64_t t, k, u;
};

static void m_start(struct meas *m)
{
	m->k = perf_read(perf_k);
	m->u = perf_read(perf_u);
	m->t = now();
}

static void m_end(struct meas *m, const char *name, long iters)
{
	uint64_t t = now() - m->t;
	uint64_t k = perf_read(perf_k) - m->k, u = perf_read(perf_u) - m->u;

	say("RESULT %-12s iters=%ld insns=%llu per_iter=%llu pmu_kernel=%llu pmu_user=%llu", name, iters,
	    (unsigned long long)t, (unsigned long long)(t / iters), (unsigned long long)k, (unsigned long long)u);
}

/* print a log file line by line (the kernel log takes at most ~1000 bytes per record) */
static void dump_file(const char *tag, const char *path, int maxlines)
{
	char line[700];
	FILE *f = fopen(path, "r");
	int n = 0;

	if (!f) {
		say("%s (no %s)", tag, path);
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		if (n++ < maxlines)
			say("%s %s", tag, line);
	}
	if (n > maxlines)
		say("%s ... %d more lines", tag, n - maxlines);
	fclose(f);
}

static void cmdline_opt(const char *cl, const char *key, char *out, size_t len)
{
	const char *p = strstr(cl, key);
	size_t i = 0;

	if (!p)
		return;
	p += strlen(key);
	while (*p && *p != ' ' && *p != '\n' && i < len - 1)
		out[i++] = *p++;
	out[i] = 0;
}

static long cmdline_num(const char *cl, const char *key, long def)
{
	char v[32] = "";

	cmdline_opt(cl, key, v, sizeof(v));
	return v[0] ? atol(v) : def;
}

/* fork + exec with stdout/stderr appended to a log file; fds listed in keep[] survive */
static pid_t spawn(char *const argv[], const char *logpath, int stdin_fd)
{
	pid_t pid = fork();

	if (pid < 0)
		die("fork");
	if (!pid) {
		int fd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
		int in = stdin_fd >= 0 ? stdin_fd : open("/dev/null", O_RDONLY);

		if (fd < 0)
			_exit(120);
		dup2(in, 0);
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
		if (in > 2)
			close(in);
		if (perf_k > 2)
			close(perf_k);
		if (perf_u > 2)
			close(perf_u);
		execve(argv[0], argv, envbuf);
		_exit(121);
	}
	return pid;
}

static int reap(pid_t pid, long timeout_ms)
{
	int st = -1;

	for (long t = 0; t < timeout_ms; t += 20) {
		if (waitpid(pid, &st, WNOHANG) == pid)
			return st;
		msleep(20);
	}
	kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	return st;
}

static pid_t start_service(void)
{
	char *argv[] = { "/usr/bin/monado-service", NULL };
	char *sargv[] = { "/usr/bin/strace", "-f", "-c", "-o", "/tmp/strace-service.txt", argv[0], NULL };
	struct stat st;
	pid_t pid;

	unlink("/run/xdg/monado_comp_ipc");
	pid = spawn(use_strace ? sargv : argv, "/tmp/service.log", -1);
	for (long t = 0; t < 900000; t += 20) {
		int ws;

		if (!stat("/run/xdg/monado_comp_ipc", &st))
			return pid;
		if (waitpid(pid, &ws, WNOHANG) == pid) {
			say("FAXINIT monado-service exited early, status 0x%x", ws);
			dump_file("SERVICE", "/tmp/service.log", 200);
			return -1;
		}
		msleep(20);
	}
	say("FAXINIT monado-service: no IPC socket");
	dump_file("SERVICE", "/tmp/service.log", 200);
	kill(pid, SIGKILL);
	return -1;
}

/* under strace the signal has to go to the service itself, so that strace sees it exit and writes its summary */
static pid_t pid_by_comm(const char *comm)
{
	char path[64], name[64];

	for (pid_t p = 2; p < 32768; p++) {
		FILE *f;

		snprintf(path, sizeof(path), "/proc/%d/comm", p);
		f = fopen(path, "r");
		if (!f)
			continue;
		name[0] = 0;
		if (fgets(name, sizeof(name), f))
			name[strcspn(name, "\n")] = 0;
		fclose(f);
		if (!strcmp(name, comm))
			return p;
	}
	return -1;
}

static void stop_service(pid_t pid)
{
	pid_t target = use_strace ? pid_by_comm("monado-service") : pid;
	int st;

	kill(target > 0 ? target : pid, SIGTERM);
	st = reap(pid, 20000);
	say("FAXINIT monado-service stopped, status 0x%x", st);
}

/* the frame loop: monado-service plus /fax/xrloop, with a window of exactly `frames` submitted frames */
static int run_xr(int measure)
{
	int c2m[2], m2c[2], st, ok = 0;
	char a_warm[24], a_frames[24], a_mark[16], a_ack[16], c;
	char *argv[] = { "/fax/xrloop", a_warm, a_frames, a_mark, a_ack, NULL };
	char *sargv[] = { "/usr/bin/strace", "-f", "-c", "-o", "/tmp/strace-client.txt",
			  argv[0],	   a_warm, a_frames, a_mark, a_ack, NULL };
	struct meas m_setup, m_win;
	pid_t svc, cli;

	if (measure)
		m_start(&m_setup);
	svc = start_service();
	if (svc < 0)
		return -1;
	if (pipe(c2m) || pipe(m2c))
		die("pipe");
	fcntl(c2m[0], F_SETFD, FD_CLOEXEC);
	fcntl(m2c[1], F_SETFD, FD_CLOEXEC);
	snprintf(a_warm, sizeof(a_warm), "%ld", warm);
	snprintf(a_frames, sizeof(a_frames), "%ld", frames);
	snprintf(a_mark, sizeof(a_mark), "%d", c2m[1]);
	snprintf(a_ack, sizeof(a_ack), "%d", m2c[0]);
	cli = spawn(use_strace ? sargv : argv, "/tmp/client.log", -1);
	close(c2m[1]);
	close(m2c[0]);

	/* blocked in read() for the whole window: this task adds nothing to the counters */
	if (read(c2m[0], &c, 1) == 1 && c == 'W') {
		if (measure) {
			m_end(&m_setup, "xr_setup", 1);
			m_start(&m_win);
		}
		if (write(m2c[1], "a", 1) != 1) {
		}
		if (read(c2m[0], &c, 1) == 1 && c == 'D') {
			if (measure)
				m_end(&m_win, "xr_frames", frames);
			ok = 1;
			if (write(m2c[1], "a", 1) != 1) {
			}
		}
	}
	close(c2m[0]);
	close(m2c[1]);
	st = reap(cli, 120000);
	say("FAXINIT xrloop %s, exit status 0x%x", ok ? "window complete" : "FAILED", st);
	dump_file("CLIENT", "/tmp/client.log", 60);
	stop_service(svc);
	dump_file("SERVICE", "/tmp/service.log", ok ? 60 : 300);
	if (use_strace) {
		dump_file("STRACE-CLIENT", "/tmp/strace-client.txt", 80);
		dump_file("STRACE-SERVICE", "/tmp/strace-service.txt", 80);
	}
	return ok && st == 0 ? 0 : -1;
}

/* stock hello_xr from the OpenXR SDK: it runs until a key arrives on stdin */
static void run_hello(void)
{
	char *argv[] = { "/usr/bin/hello_xr", "-g", "Vulkan2", NULL };
	int in[2], st;
	pid_t svc, cli;

	svc = start_service();
	if (svc < 0)
		return;
	if (pipe(in))
		die("pipe");
	fcntl(in[1], F_SETFD, FD_CLOEXEC);
	cli = spawn(argv, "/tmp/hello.log", in[0]);
	close(in[0]);
	msleep(hello_s * 1000);
	if (write(in[1], "\n", 1) != 1) {
	}
	st = reap(cli, 120000);
	close(in[1]);
	say("FAXINIT hello_xr ran %ld s, exit status 0x%x", hello_s, st);
	dump_file("HELLO", "/tmp/hello.log", 80);
	stop_service(svc);
}

static void run_andtests(void)
{
	char *argv[] = { "/fax/andtests", andarg, NULL };
	pid_t pid = spawn(argv, "/tmp/andtests.log", -1);
	int st = reap(pid, 3600000);

	say("FAXINIT andtests %s, exit status 0x%x", andarg, st);
	dump_file("AND:", "/tmp/andtests.log", 200);
}

/* raw profile to the virtio disk that is not the root filesystem: "PGOPROF\0", u64 length, data */
static void dump_profile(void)
{
	static char buf[1 << 16];
	struct {
		char magic[8];
		uint64_t len;
	} hdr = { "PGOPROF", 0 };
	struct stat root, st;
	const char *devs[] = { "/dev/vda", "/dev/vdb", "/dev/vdc" }, *dev = NULL;
	uint64_t total = 0;
	ssize_t n;
	int fd, out;

	if (stat("/", &root))
		die("stat /");
	for (int i = 0; i < 3; i++)
		if (!stat(devs[i], &st) && S_ISBLK(st.st_mode) && st.st_rdev != root.st_dev) {
			dev = devs[i];
			break;
		}
	if (!dev)
		die("no profile disk");
	fd = open("/sys/kernel/debug/pgo/vmlinux.profraw", O_RDONLY);
	if (fd < 0)
		die("open profraw");
	out = open(dev, O_WRONLY);
	if (out < 0)
		die("open profile disk");
	if (lseek(out, sizeof(hdr), SEEK_SET) < 0)
		die("lseek");
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		if (write(out, buf, n) != n)
			die("write profile");
		total += n;
	}
	if (n < 0)
		die("read profraw");
	hdr.len = total;
	if (pwrite(out, &hdr, sizeof(hdr), 0) != sizeof(hdr))
		die("write header");
	if (fsync(out))
		die("fsync");
	close(out);
	say("FAXINIT DUMP bytes=%llu to %s", (unsigned long long)total, dev);
}

int main(void)
{
	static char cl[2048];
	int fd, n, train, measure, rc = 0;

	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL); /* EBUSY when the kernel already mounted it */
	fd = open("/dev/console", O_RDWR);
	if (fd < 0)
		fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) {
		dup2(fd, 0);
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
	}
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	mount("debugfs", "/sys/kernel/debug", "debugfs", 0, NULL);
	mount("tmpfs", "/run", "tmpfs", 0, "mode=755");
	mount("tmpfs", "/tmp", "tmpfs", 0, "mode=1777");
	mkdir("/dev/shm", 01777);
	mount("tmpfs", "/dev/shm", "tmpfs", 0, "mode=1777");
	mkdir("/run/xdg", 0700);
	mkdir("/tmp/home", 0700);
	mkdir("/tmp/cache", 0700);
	mkdir("/tmp/config", 0700);

	fd = open("/proc/cmdline", O_RDONLY);
	n = fd >= 0 ? read(fd, cl, sizeof(cl) - 1) : 0;
	if (fd >= 0)
		close(fd);
	cl[n > 0 ? n : 0] = 0;
	cmdline_opt(cl, "fax.mode=", mode, sizeof(mode));
	frames = cmdline_num(cl, "fax.frames=", frames);
	warm = cmdline_num(cl, "fax.warm=", warm);
	use_null = cmdline_num(cl, "fax.null=", use_null);
	hello_s = cmdline_num(cl, "fax.hello=", hello_s);
	use_strace = cmdline_num(cl, "fax.strace=", 0) && !strcmp(mode, "dry");
	train = !strcmp(mode, "train");
	measure = !strcmp(mode, "measure");
	strcpy(andarg, measure ? "measure" : "train");
	cmdline_opt(cl, "fax.and=", andarg, sizeof(andarg));
	for (n = 0; child_env[n]; n++)
		envbuf[n] = child_env[n];
	if (!use_null)
		envbuf[n - 1] = NULL;

	say("FAXINIT START mode=%s frames=%ld warm=%ld null=%ld hello=%ld and=%s", mode, frames, warm, use_null,
	    hello_s, andarg);
	{
		char line[256] = "";
		FILE *f = fopen("/proc/version", "r");

		if (f && fgets(line, sizeof(line), f))
			say("VERSION %s", line);
		if (f)
			fclose(f);
	}

	if (train) {
		fd = open("/sys/kernel/debug/pgo/reset", O_WRONLY);
		if (fd < 0 || write(fd, "1", 1) != 1)
			die("pgo reset (is this an instrumented kernel?)");
		close(fd);
		say("FAXINIT counters reset");
	} else if (measure) {
		perf_k = perf_open(1, 0);
		perf_u = perf_open(0, 1);
		say("PERF kernel_fd=%d user_fd=%d errno=%d", perf_k, perf_u, perf_k < 0 || perf_u < 0 ? errno : 0);
	}

	if (run_xr(measure))
		rc = 1;
	if (!measure && hello_s > 0)
		run_hello();
	if (strcmp(andarg, "none"))
		run_andtests();
	if (train)
		dump_profile();
	say("FAXINIT DONE rc=%d monotonic_ns=%llu", rc, (unsigned long long)now());
	poweroff();
	return 0;
}
