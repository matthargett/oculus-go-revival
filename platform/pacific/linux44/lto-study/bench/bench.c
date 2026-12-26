/*
 * Kernel-path micro-workload, run as /init under QEMU -icount shift=0 -smp 1.
 * With icount shift=0 the guest's virtual clock advances 1 ns per executed
 * instruction, so a CLOCK_MONOTONIC delta over a section that never idles is
 * the number of guest instructions executed (user + kernel + interrupts).
 * Every loop has a fixed iteration count.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <linux/perf_event.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int perf_k = -1, perf_u = -1;	/* instructions: kernel-only, user-only */

static uint64_t now(void)
{
	struct timespec ts;
	syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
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
	a.inherit = 1;
	/* pid 0, cpu -1: this task and (inherit) threads/children created later */
	return syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}

static uint64_t perf_read(int fd)
{
	uint64_t v = 0;
	if (fd < 0 || read(fd, &v, sizeof(v)) != sizeof(v))
		return 0;
	return v;
}

struct meas { uint64_t t, k, u; };
static void m_start(struct meas *m) { m->k = perf_read(perf_k); m->u = perf_read(perf_u); m->t = now(); }
static void m_end(struct meas *m, const char *name, long iters)
{
	uint64_t t = now() - m->t;
	uint64_t k = perf_read(perf_k) - m->k, u = perf_read(perf_u) - m->u;
	printf("RESULT %-12s iters=%ld insns=%llu per_iter=%llu pmu_kernel=%llu pmu_user=%llu\n",
	       name, iters, (unsigned long long)t, (unsigned long long)(t / iters),
	       (unsigned long long)k, (unsigned long long)u);
	fflush(stdout);
}

static long sys_futex(int *uaddr, int op, int val)
{
	return syscall(SYS_futex, uaddr, op, val, NULL, NULL, 0);
}

/* ---- futex ping-pong ---- */
#define N_FUTEX 20000
static int ftx_turn;	/* 0: main's turn, 1: peer's turn */
static void *futex_peer(void *arg)
{
	for (long i = 0; i < N_FUTEX; i++) {
		while (__atomic_load_n(&ftx_turn, __ATOMIC_SEQ_CST) != 1)
			sys_futex(&ftx_turn, FUTEX_WAIT, 0);
		__atomic_store_n(&ftx_turn, 0, __ATOMIC_SEQ_CST);
		sys_futex(&ftx_turn, FUTEX_WAKE, 1);
	}
	return NULL;
}
static void t_futex(void)
{
	pthread_t th;
	struct meas m;
	ftx_turn = 0;
	pthread_create(&th, NULL, futex_peer, NULL);
	m_start(&m);
	for (long i = 0; i < N_FUTEX; i++) {
		__atomic_store_n(&ftx_turn, 1, __ATOMIC_SEQ_CST);
		sys_futex(&ftx_turn, FUTEX_WAKE, 1);
		while (__atomic_load_n(&ftx_turn, __ATOMIC_SEQ_CST) != 0)
			sys_futex(&ftx_turn, FUTEX_WAIT, 1);
	}
	m_end(&m, "futex", N_FUTEX);
	pthread_join(th, NULL);
}

/* ---- pipe ping-pong ---- */
#define N_PIPE 20000
static int p_ab[2], p_ba[2];
static void *pipe_peer(void *arg)
{
	char c;
	for (long i = 0; i < N_PIPE; i++) {
		if (read(p_ab[0], &c, 1) != 1) abort();
		if (write(p_ba[1], &c, 1) != 1) abort();
	}
	return NULL;
}
static void t_pipe(void)
{
	pthread_t th;
	struct meas m;
	char c = 'x';
	if (pipe(p_ab) || pipe(p_ba)) abort();
	pthread_create(&th, NULL, pipe_peer, NULL);
	m_start(&m);
	for (long i = 0; i < N_PIPE; i++) {
		if (write(p_ab[1], &c, 1) != 1) abort();
		if (read(p_ba[0], &c, 1) != 1) abort();
	}
	m_end(&m, "pipe", N_PIPE);
	pthread_join(th, NULL);
	close(p_ab[0]); close(p_ab[1]); close(p_ba[0]); close(p_ba[1]);
}

/* ---- sched_yield between two threads ---- */
#define N_YIELD 50000
static int yield_go[2], yield_done[2];
static void *yield_peer(void *arg)
{
	char c;
	if (read(yield_go[0], &c, 1) != 1) abort();
	for (long i = 0; i < N_YIELD; i++)
		sched_yield();
	if (write(yield_done[1], &c, 1) != 1) abort();
	return NULL;
}
static void t_yield(void)
{
	pthread_t th;
	struct meas m;
	char c = 'x';
	if (pipe(yield_go) || pipe(yield_done)) abort();
	pthread_create(&th, NULL, yield_peer, NULL);
	m_start(&m);
	if (write(yield_go[1], &c, 1) != 1) abort();
	for (long i = 0; i < N_YIELD; i++)
		sched_yield();
	/* both threads do exactly N_YIELD yields inside the measured window */
	if (read(yield_done[0], &c, 1) != 1) abort();
	m_end(&m, "sched_yield", N_YIELD);
	pthread_join(th, NULL);
	close(yield_go[0]); close(yield_go[1]); close(yield_done[0]); close(yield_done[1]);
}

/* ---- mmap + touch + munmap ---- */
#define N_MMAP 2000
#define MMAP_PAGES 64
static void t_mmap(void)
{
	struct meas m;
	long ps = sysconf(_SC_PAGESIZE);
	m_start(&m);
	for (long i = 0; i < N_MMAP; i++) {
		volatile char *p = mmap(NULL, MMAP_PAGES * ps, PROT_READ | PROT_WRITE,
					MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (p == MAP_FAILED) abort();
		for (long j = 0; j < MMAP_PAGES; j++)
			p[j * ps] = 1;
		munmap((void *)p, MMAP_PAGES * ps);
	}
	m_end(&m, "mmap_fault", N_MMAP);
}

/* ---- epoll_wait on an eventfd ---- */
#define N_EPOLL 50000
static void t_epoll(void)
{
	struct meas m;
	struct epoll_event ev = { .events = EPOLLIN }, out;
	uint64_t v = 1;
	int efd = eventfd(0, 0), ep = epoll_create1(0);
	if (efd < 0 || ep < 0 || epoll_ctl(ep, EPOLL_CTL_ADD, efd, &ev)) abort();
	m_start(&m);
	for (long i = 0; i < N_EPOLL; i++) {
		if (write(efd, &v, 8) != 8) abort();
		if (epoll_wait(ep, &out, 1, -1) != 1) abort();
		if (read(efd, &v, 8) != 8) abort();
		v = 1;
	}
	m_end(&m, "epoll_evfd", N_EPOLL);
	close(ep); close(efd);
}

/* ---- clock_gettime as a real system call ---- */
#define N_CLOCK 100000
static void t_clock(void)
{
	struct meas m;
	struct timespec ts;
	m_start(&m);
	for (long i = 0; i < N_CLOCK; i++)
		syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
	m_end(&m, "clock_gettime", N_CLOCK);
}

/* ---- minimal syscall round trip ---- */
#define N_GETPPID 100000
static void t_getppid(void)
{
	struct meas m;
	m_start(&m);
	for (long i = 0; i < N_GETPPID; i++)
		syscall(SYS_getppid);
	m_end(&m, "getppid", N_GETPPID);
}

/* ---- page-cache file I/O on the rootfs (ramfs/tmpfs) ---- */
#define N_FILEIO 20000
static void t_fileio(void)
{
	struct meas m;
	static char buf[4096];
	int fd = open("/bench.tmp", O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0) abort();
	memset(buf, 0x5a, sizeof(buf));
	m_start(&m);
	for (long i = 0; i < N_FILEIO; i++) {
		if (pwrite(fd, buf, sizeof(buf), (i & 15) * 4096) != sizeof(buf)) abort();
		if (pread(fd, buf, sizeof(buf), (i & 15) * 4096) != sizeof(buf)) abort();
	}
	m_end(&m, "file_rw_4k", N_FILEIO);
	close(fd);
	unlink("/bench.tmp");
}

/* ---- path lookup: open + fstat + close ---- */
#define N_OPEN 20000
static void t_open(void)
{
	struct meas m;
	struct stat st;
	m_start(&m);
	for (long i = 0; i < N_OPEN; i++) {
		int fd = open("/init", O_RDONLY);
		if (fd < 0 || fstat(fd, &st)) abort();
		close(fd);
	}
	m_end(&m, "open_fstat", N_OPEN);
}

/* ---- process creation ---- */
#define N_FORK 500
static void t_fork(void)
{
	struct meas m;
	m_start(&m);
	for (long i = 0; i < N_FORK; i++) {
		pid_t pid = fork();
		if (pid == 0)
			_exit(0);
		if (pid < 0 || waitpid(pid, NULL, 0) != pid) abort();
	}
	m_end(&m, "fork_wait", N_FORK);
}

int main(int argc, char **argv)
{
	struct timespec ts = { 0, 0 };

	mkdir("/dev", 0755);
	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
	mkdir("/proc", 0755);
	mount("proc", "/proc", "proc", 0, NULL);
	if (getpid() == 1) {
		/*
		 * On this kernel the PL011 never binds under QEMU (its AMBA
		 * device add is deferred on the qcom clock framework), so
		 * there may be no /dev/console: fall back to the kernel log,
		 * which the earlycon prints (keep_bootcon).
		 */
		int fd = open("/dev/console", O_RDWR);
		if (fd < 0)
			fd = open("/dev/kmsg", O_WRONLY);
		if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
	}
	setvbuf(stdout, NULL, _IONBF, 0);
	printf("BENCH START pid=%d\n", getpid());
	{
		char line[256];
		FILE *f = fopen("/proc/version", "r");
		if (f && fgets(line, sizeof(line), f)) printf("VERSION %s", line);
		if (f) fclose(f);
	}

	perf_k = perf_open(1, 0);
	perf_u = perf_open(0, 1);
	printf("PERF kernel_fd=%d user_fd=%d errno=%d\n", perf_k, perf_u, perf_k < 0 || perf_u < 0 ? errno : 0);

	/* two passes: the first also warms caches/slabs; both are reported */
	for (int pass = 1; pass <= 2; pass++) {
		printf("PASS %d\n", pass);
		t_futex();
		t_pipe();
		t_yield();
		t_mmap();
		t_epoll();
		t_clock();
		t_getppid();
		t_fileio();
		t_open();
		t_fork();
	}
	clock_gettime(CLOCK_MONOTONIC, &ts);
	printf("BENCH DONE monotonic_ns=%lld\n", (long long)ts.tv_sec * 1000000000ll + ts.tv_nsec);
	sync();
	reboot(RB_POWER_OFF);
	for (;;) pause();
	return 0;
}
