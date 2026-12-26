/*
 * Android-specific kernel paths that a Linux OpenXR runtime does not touch
 * but the device does: binder, ashmem and the staging sync framework
 * (sw_sync). Plain ioctls, no Android userland. Static binary.
 *
 * usage: andtests train|measure
 *   train    long loops, for the PGO training run
 *   measure  short loops with fixed counts and RESULT lines in the format of
 *            bench.c (run under -icount shift=0 -smp 1)
 *
 * Every device node is checked first; a missing node is reported as SKIP.
 * ION is only reported: the msm ION driver needs its device tree node and
 * does not probe on the QEMU virt machine, so there is no /dev/ion to test.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <linux/android/binder.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>

/* ---- measurement, as in bench.c ---- */
static int perf_k = -1, perf_u = -1;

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

	printf("RESULT %-12s iters=%ld insns=%llu per_iter=%llu pmu_kernel=%llu pmu_user=%llu\n", name, iters,
	       (unsigned long long)t, (unsigned long long)(t / iters), (unsigned long long)k, (unsigned long long)u);
	fflush(stdout);
}

#define FAIL(...)                                                              \
	do {                                                                   \
		printf("ANDTESTS FAIL " __VA_ARGS__);                          \
		printf(" (errno %d)\n", errno);                                \
		fflush(stdout);                                                \
		exit(1);                                                       \
	} while (0)

/* ---- ashmem (drivers/staging/android/uapi/ashmem.h) ---- */
#define ASHMEM_NAME_LEN 256
struct ashmem_pin {
	uint32_t offset, len;
};
#define ASHMEM_SET_NAME _IOW(0x77, 1, char[ASHMEM_NAME_LEN])
#define ASHMEM_GET_NAME _IOR(0x77, 2, char[ASHMEM_NAME_LEN])
#define ASHMEM_SET_SIZE _IOW(0x77, 3, size_t)
#define ASHMEM_GET_SIZE _IO(0x77, 4)
#define ASHMEM_SET_PROT_MASK _IOW(0x77, 5, unsigned long)
#define ASHMEM_GET_PROT_MASK _IO(0x77, 6)
#define ASHMEM_PIN _IOW(0x77, 7, struct ashmem_pin)
#define ASHMEM_UNPIN _IOW(0x77, 8, struct ashmem_pin)
#define ASHMEM_GET_PIN_STATUS _IO(0x77, 9)
#define ASHMEM_PURGE_ALL_CACHES _IO(0x77, 10)

static int ashmem_create(const char *name, size_t size)
{
	char buf[ASHMEM_NAME_LEN] = "";
	int fd = open("/dev/ashmem", O_RDWR | O_CLOEXEC);

	if (fd < 0)
		return -1;
	strncpy(buf, name, sizeof(buf) - 1);
	if (ioctl(fd, ASHMEM_SET_NAME, buf) || ioctl(fd, ASHMEM_SET_SIZE, size)) {
		close(fd);
		return -1;
	}
	return fd;
}

static void t_ashmem(long n)
{
	struct meas m;
	long purged = 0;

	if (access("/dev/ashmem", F_OK)) {
		printf("ANDTESTS SKIP ashmem: no /dev/ashmem\n");
		return;
	}
	m_start(&m);
	for (long i = 0; i < n; i++) {
		size_t size = 4096ul << (i % 6); /* 4 KiB .. 128 KiB */
		struct ashmem_pin pin = { 0, 0 };
		char name[ASHMEM_NAME_LEN];
		volatile char *p;
		int fd = ashmem_create("fax-region", size), r;

		if (fd < 0)
			FAIL("ashmem create");
		if (ioctl(fd, ASHMEM_GET_SIZE, 0) != (int)size)
			FAIL("ashmem get size");
		p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (p == MAP_FAILED)
			FAIL("ashmem mmap");
		for (size_t o = 0; o < size; o += 4096)
			p[o] = (char)i;
		if (ioctl(fd, ASHMEM_GET_NAME, name) || strcmp(name, "fax-region"))
			FAIL("ashmem get name");
		if (ioctl(fd, ASHMEM_SET_PROT_MASK, (unsigned long)PROT_READ) ||
		    ioctl(fd, ASHMEM_GET_PROT_MASK, 0) != PROT_READ)
			FAIL("ashmem prot mask");
		if (ioctl(fd, ASHMEM_UNPIN, &pin))
			FAIL("ashmem unpin");
		if (ioctl(fd, ASHMEM_GET_PIN_STATUS, &pin) != 0) /* 0: some page is unpinned */
			FAIL("ashmem pin status");
		if ((i & 255) == 255 && ioctl(fd, ASHMEM_PURGE_ALL_CACHES, 0) < 0)
			FAIL("ashmem purge");
		r = ioctl(fd, ASHMEM_PIN, &pin);
		if (r < 0)
			FAIL("ashmem pin");
		purged += r;
		if (p[0] != (char)i && !r)
			FAIL("ashmem content lost without a purge");
		munmap((void *)p, size);
		close(fd);
	}
	m_end(&m, "ashmem", n);
	printf("ANDTESTS ashmem ok n=%ld purged=%ld\n", n, purged);
}

/* ---- staging sync + sw_sync (drivers/staging/android/uapi/{sync,sw_sync}.h in 4.4) ---- */
struct sw_sync_create_fence_data {
	uint32_t value;
	char name[32];
	int32_t fence;
};
#define SW_SYNC_IOC_CREATE_FENCE _IOWR('W', 0, struct sw_sync_create_fence_data)
#define SW_SYNC_IOC_INC _IOW('W', 1, uint32_t)
struct sync_merge_data {
	int32_t fd2;
	char name[32];
	int32_t fence;
};
struct sync_fence_info_data {
	uint32_t len;
	char name[32];
	int32_t status;
	uint8_t pt_info[0];
};
#define SYNC_IOC_WAIT _IOW('>', 0, int32_t)
#define SYNC_IOC_MERGE _IOWR('>', 1, struct sync_merge_data)
#define SYNC_IOC_FENCE_INFO _IOWR('>', 2, struct sync_fence_info_data)

static int sync_w_in[2], sync_w_out[2];

static void *sync_waiter(void *arg)
{
	int fd, r;
	int32_t forever = -1;

	while (read(sync_w_in[0], &fd, sizeof(fd)) == sizeof(fd) && fd >= 0) {
		r = ioctl(fd, SYNC_IOC_WAIT, &forever);
		if (write(sync_w_out[1], &r, sizeof(r)) != sizeof(r))
			break;
	}
	return NULL;
}

static void t_sync(long n)
{
	struct meas m;
	pthread_t th;
	uint32_t value = 0;
	int tl, stop = -1;

	tl = open("/dev/sw_sync", O_RDWR | O_CLOEXEC);
	if (tl < 0) {
		printf("ANDTESTS SKIP sync: no /dev/sw_sync (errno %d)\n", errno);
		return;
	}
	if (pipe(sync_w_in) || pipe(sync_w_out) || pthread_create(&th, NULL, sync_waiter, NULL))
		FAIL("sync waiter");
	m_start(&m);
	for (long i = 0; i < n; i++) {
		struct sw_sync_create_fence_data a = { value + 1, "fax-a", -1 }, b = { value + 2, "fax-b", -1 };
		struct sync_merge_data mg = { -1, "fax-merged", -1 };
		union {
			struct sync_fence_info_data d;
			char raw[512];
		} info;
		struct pollfd pfd;
		int32_t t0 = 0, forever = -1;
		uint32_t inc = 1;
		int r;

		if (ioctl(tl, SW_SYNC_IOC_CREATE_FENCE, &a) || ioctl(tl, SW_SYNC_IOC_CREATE_FENCE, &b))
			FAIL("sw_sync create fence");
		mg.fd2 = b.fence;
		if (ioctl(a.fence, SYNC_IOC_MERGE, &mg))
			FAIL("sync merge");
		memset(&info, 0, sizeof(info));
		info.d.len = sizeof(info);
		if (ioctl(mg.fence, SYNC_IOC_FENCE_INFO, &info) || info.d.status != 0)
			FAIL("sync fence info (status %d)", info.d.status);
		pfd.fd = mg.fence;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, 0) != 0)
			FAIL("sync poll: unsignalled fence is readable");
		if (ioctl(mg.fence, SYNC_IOC_WAIT, &t0) != -1 || errno != ETIME)
			FAIL("sync wait(0) on an unsignalled fence");
		/* every 4th round a second thread blocks in SYNC_IOC_WAIT on the merged fence */
		if ((i & 3) == 3) {
			if (write(sync_w_in[1], &mg.fence, sizeof(int)) != sizeof(int))
				FAIL("sync waiter pipe");
			sched_yield();
		}
		if (ioctl(tl, SW_SYNC_IOC_INC, &inc)) /* signals a */
			FAIL("sw_sync inc");
		if (ioctl(a.fence, SYNC_IOC_WAIT, &forever))
			FAIL("sync wait on a");
		if (ioctl(tl, SW_SYNC_IOC_INC, &inc)) /* signals b and the merged fence */
			FAIL("sw_sync inc");
		if (ioctl(mg.fence, SYNC_IOC_WAIT, &forever))
			FAIL("sync wait on merged");
		if (poll(&pfd, 1, 0) != 1)
			FAIL("sync poll: signalled fence is not readable");
		if ((i & 3) == 3 && (read(sync_w_out[0], &r, sizeof(r)) != sizeof(r) || r))
			FAIL("sync waiter result");
		value += 2;
		close(a.fence);
		close(b.fence);
		close(mg.fence);
	}
	m_end(&m, "sw_sync", n);
	if (write(sync_w_in[1], &stop, sizeof(stop)) != sizeof(stop))
		FAIL("sync waiter stop");
	pthread_join(th, NULL);
	close(tl);
	printf("ANDTESTS sync ok n=%ld\n", n);
}

/* ---- binder ---- */
#define BINDER_MAP (1ul << 20)
enum { C_PING = 1, C_GETFD, C_PUTFD, C_CALLBACK, C_ONEWAY, C_EXIT, C_CB = 100 };

struct bstate {
	int fd;
	char out[1024]; /* queued BC_ commands, written by the next BINDER_WRITE_READ */
	size_t out_len;
	int is_server, exit_seen, share_fd;
	long served, oneway_seen, callbacks;
};

static void b_out(struct bstate *b, const void *p, size_t n)
{
	if (b->out_len + n > sizeof(b->out))
		FAIL("binder out buffer");
	memcpy(b->out + b->out_len, p, n);
	b->out_len += n;
}

static void b_cmd(struct bstate *b, uint32_t cmd)
{
	b_out(b, &cmd, sizeof(cmd));
}

static void b_open(struct bstate *b)
{
	struct binder_version v;

	memset(b, 0, sizeof(*b));
	b->fd = open("/dev/binder", O_RDWR | O_CLOEXEC);
	if (b->fd < 0)
		FAIL("open /dev/binder");
	if (ioctl(b->fd, BINDER_VERSION, &v) || v.protocol_version != BINDER_CURRENT_PROTOCOL_VERSION)
		FAIL("binder version %d", v.protocol_version);
	if (mmap(NULL, BINDER_MAP, PROT_READ, MAP_PRIVATE, b->fd, 0) == MAP_FAILED)
		FAIL("binder mmap");
}

static void b_queue_txn(struct bstate *b, uint32_t cmd, uint32_t handle, uint32_t code, uint32_t flags,
			const void *data, size_t dlen, const binder_size_t *offs, size_t olen)
{
	struct binder_transaction_data t;

	memset(&t, 0, sizeof(t));
	t.target.handle = handle;
	t.code = code;
	t.flags = flags;
	t.data_size = dlen;
	t.offsets_size = olen;
	t.data.ptr.buffer = (binder_uintptr_t)(uintptr_t)data;
	t.data.ptr.offsets = (binder_uintptr_t)(uintptr_t)offs;
	b_cmd(b, cmd);
	b_out(b, &t, sizeof(t));
}

static int b_call(struct bstate *b, uint32_t handle, uint32_t code, uint32_t flags, const void *data, size_t dlen,
		  const binder_size_t *offs, size_t olen, void *reply, size_t rlen, int *reply_fd);

/* a transaction arrived for this process */
static void b_serve(struct bstate *b, struct binder_transaction_data *t)
{
	static char rdata[64];
	static binder_size_t roffs[1];
	size_t rlen = 0, rolen = 0;
	const char *in = (const char *)(uintptr_t)t->data.ptr.buffer;
	const binder_size_t *ioffs = (const binder_size_t *)(uintptr_t)t->data.ptr.offsets;

	b->served++;
	switch (t->code) {
	case C_PING:
	case C_CB:
		rlen = t->data_size < sizeof(rdata) ? t->data_size : sizeof(rdata);
		memcpy(rdata, in, rlen);
		break;
	case C_GETFD: {
		struct binder_fd_object *fo = (void *)rdata;

		memset(fo, 0, sizeof(*fo));
		fo->hdr.type = BINDER_TYPE_FD;
		fo->fd = b->share_fd;
		rlen = sizeof(*fo);
		roffs[0] = 0;
		rolen = sizeof(roffs);
		break;
	}
	case C_PUTFD: {
		const struct binder_fd_object *fo = (const void *)(in + ioffs[0]);
		struct stat st;

		if (t->offsets_size != sizeof(binder_size_t) || fo->hdr.type != BINDER_TYPE_FD || fstat(fo->fd, &st))
			FAIL("binder: bad fd object in request");
		close(fo->fd);
		break;
	}
	case C_CALLBACK: {
		const struct flat_binder_object *o = (const void *)(in + ioffs[0]);
		struct binder_transaction_data keep = *t;
		uint32_t h, cmd[2];
		char msg[16] = "callback", back[16];

		if (t->offsets_size != sizeof(binder_size_t) || o->hdr.type != BINDER_TYPE_HANDLE)
			FAIL("binder: no handle in callback request (type 0x%x)", o->hdr.type);
		h = o->handle;
		cmd[0] = BC_INCREFS;
		cmd[1] = h;
		b_out(b, cmd, sizeof(cmd));
		cmd[0] = BC_ACQUIRE;
		b_out(b, cmd, sizeof(cmd));
		/* nested call into the client while its original call is still open */
		if (b_call(b, h, C_CB, 0, msg, sizeof(msg), NULL, 0, back, sizeof(back), NULL) != sizeof(msg) ||
		    memcmp(msg, back, sizeof(msg)))
			FAIL("binder: callback reply");
		cmd[0] = BC_RELEASE;
		b_out(b, cmd, sizeof(cmd));
		cmd[0] = BC_DECREFS;
		b_out(b, cmd, sizeof(cmd));
		b->callbacks++;
		*t = keep;
		break;
	}
	case C_ONEWAY:
		b->oneway_seen++;
		break;
	case C_EXIT:
		b->exit_seen = 1;
		memcpy(rdata, &b->oneway_seen, sizeof(long));
		memcpy(rdata + sizeof(long), &b->callbacks, sizeof(long));
		rlen = 2 * sizeof(long);
		break;
	default:
		FAIL("binder: unknown code %u", t->code);
	}
	b_cmd(b, BC_FREE_BUFFER);
	b_out(b, &t->data.ptr.buffer, sizeof(binder_uintptr_t));
	if (!(t->flags & TF_ONE_WAY))
		b_queue_txn(b, BC_REPLY, 0, 0, 0, rdata, rlen, roffs, rolen);
}

/*
 * One BINDER_WRITE_READ that flushes the queued commands and reads, the way
 * libbinder's IPCThreadState::talkWithDriver does. Returns 1 when a BR_REPLY
 * was consumed, 2 after BR_TRANSACTION_COMPLETE with want == 2, 0 otherwise.
 */
static int b_pump(struct bstate *b, int want, void *reply, size_t rlen, int *reply_fd, long *got)
{
	struct binder_write_read bwr;
	char in[512], *p, *end;
	int ret = 0;

	memset(&bwr, 0, sizeof(bwr));
	bwr.write_buffer = (binder_uintptr_t)(uintptr_t)b->out;
	bwr.write_size = b->out_len;
	bwr.read_buffer = (binder_uintptr_t)(uintptr_t)in;
	bwr.read_size = sizeof(in);
	if (ioctl(b->fd, BINDER_WRITE_READ, &bwr) < 0) {
		if (errno == EINTR)
			return 0;
		FAIL("BINDER_WRITE_READ");
	}
	if (bwr.write_consumed != b->out_len)
		FAIL("binder: short write");
	b->out_len = 0;
	p = in;
	end = in + bwr.read_consumed;
	while (p < end) {
		uint32_t cmd;

		memcpy(&cmd, p, sizeof(cmd));
		p += sizeof(cmd);
		switch (cmd) {
		case BR_NOOP:
		case BR_SPAWN_LOOPER:
		case BR_OK:
			break;
		case BR_TRANSACTION_COMPLETE:
			if (want == 2)
				ret = 2;
			break;
		case BR_INCREFS:
		case BR_ACQUIRE:
			b_cmd(b, cmd == BR_INCREFS ? BC_INCREFS_DONE : BC_ACQUIRE_DONE);
			b_out(b, p, sizeof(struct binder_ptr_cookie));
			p += sizeof(struct binder_ptr_cookie);
			break;
		case BR_RELEASE:
		case BR_DECREFS:
			p += sizeof(struct binder_ptr_cookie);
			break;
		case BR_TRANSACTION: {
			struct binder_transaction_data t;

			memcpy(&t, p, sizeof(t));
			p += sizeof(t);
			b_serve(b, &t);
			break;
		}
		case BR_REPLY: {
			struct binder_transaction_data t;

			memcpy(&t, p, sizeof(t));
			p += sizeof(t);
			if (want != 1)
				FAIL("binder: unexpected reply");
			if (t.flags & TF_STATUS_CODE)
				FAIL("binder: status reply");
			if (reply_fd) {
				const struct binder_fd_object *fo = (const void *)(uintptr_t)(
					t.data.ptr.buffer + *(const binder_size_t *)(uintptr_t)t.data.ptr.offsets);

				if (t.offsets_size != sizeof(binder_size_t) || fo->hdr.type != BINDER_TYPE_FD)
					FAIL("binder: no fd in reply");
				*reply_fd = fo->fd;
			} else if (reply) {
				memcpy(reply, (const void *)(uintptr_t)t.data.ptr.buffer,
				       t.data_size < rlen ? t.data_size : rlen);
			}
			*got = t.data_size;
			b_cmd(b, BC_FREE_BUFFER);
			b_out(b, &t.data.ptr.buffer, sizeof(binder_uintptr_t));
			ret = 1;
			break;
		}
		case BR_ERROR: {
			int32_t e;

			memcpy(&e, p, sizeof(e));
			FAIL("binder: BR_ERROR %d", e);
		}
		case BR_DEAD_REPLY:
			FAIL("binder: BR_DEAD_REPLY");
		case BR_FAILED_REPLY:
			FAIL("binder: BR_FAILED_REPLY (code context: server=%d)", b->is_server);
		default:
			FAIL("binder: unhandled return command 0x%x", cmd);
		}
	}
	return ret;
}

/* synchronous or one-way call; returns the reply length */
static int b_call(struct bstate *b, uint32_t handle, uint32_t code, uint32_t flags, const void *data, size_t dlen,
		  const binder_size_t *offs, size_t olen, void *reply, size_t rlen, int *reply_fd)
{
	int want = (flags & TF_ONE_WAY) ? 2 : 1;
	long got = 0;

	b_queue_txn(b, BC_TRANSACTION, handle, code, flags, data, dlen, offs, olen);
	while (b_pump(b, want, reply, rlen, reply_fd, &got) != want)
		;
	return (int)got;
}

static void binder_server(int ready_fd)
{
	struct flat_binder_object mgr;
	struct bstate b;
	uint32_t zero = 0;
	long dummy;

	b_open(&b);
	b.is_server = 1;
	b.share_fd = ashmem_create("fax-binder-fd", 4096);
	if (b.share_fd < 0)
		b.share_fd = open("/dev/null", O_RDWR);
	if (ioctl(b.fd, BINDER_SET_MAX_THREADS, &zero))
		FAIL("BINDER_SET_MAX_THREADS");
	/* the EXT form lets the context manager node accept file descriptors */
	memset(&mgr, 0, sizeof(mgr));
	mgr.hdr.type = BINDER_TYPE_BINDER;
	mgr.flags = FLAT_BINDER_FLAG_ACCEPTS_FDS | 0x7f;
	for (int tries = 0;; tries++) {
		struct timespec ts = { 0, 10000000 };

		if (!ioctl(b.fd, BINDER_SET_CONTEXT_MGR_EXT, &mgr) || !ioctl(b.fd, BINDER_SET_CONTEXT_MGR, &zero))
			break;
		/* EBUSY until the previous context manager's deferred release has run */
		if (errno != EBUSY || tries > 500)
			FAIL("BINDER_SET_CONTEXT_MGR");
		nanosleep(&ts, NULL);
	}
	b_cmd(&b, BC_ENTER_LOOPER);
	if (write(ready_fd, "r", 1) != 1)
		FAIL("binder ready pipe");
	while (!b.exit_seen)
		b_pump(&b, 0, NULL, 0, NULL, &dummy);
	b_pump(&b, 2, NULL, 0, NULL, &dummy); /* flush the last reply */
	_exit(0);
}

static void t_binder(long n)
{
	struct flat_binder_object node;
	struct binder_fd_object fo;
	binder_size_t off0 = 0;
	struct bstate b;
	struct meas m;
	long stats[2] = { 0, 0 }, n_fd = 0, n_put = 0, n_cb = 0, n_ow = 0;
	char msg[32], back[32];
	int rp[2], st, myfd;
	pid_t pid;
	char c;

	if (access("/dev/binder", F_OK)) {
		printf("ANDTESTS SKIP binder: no /dev/binder\n");
		return;
	}
	if (pipe(rp))
		FAIL("pipe");
	m_start(&m);
	pid = fork();
	if (pid < 0)
		FAIL("fork");
	if (!pid) {
		close(rp[0]);
		binder_server(rp[1]);
	}
	close(rp[1]);
	if (read(rp[0], &c, 1) != 1)
		FAIL("binder server did not start");
	b_open(&b);
	myfd = ashmem_create("fax-client-fd", 8192);
	if (myfd < 0)
		myfd = open("/dev/null", O_RDWR);
	memset(&node, 0, sizeof(node));
	node.hdr.type = BINDER_TYPE_BINDER;
	node.flags = 0x7f | FLAT_BINDER_FLAG_ACCEPTS_FDS;
	node.binder = 0x1000;
	node.cookie = 0x2000;
	memset(&fo, 0, sizeof(fo));
	fo.hdr.type = BINDER_TYPE_FD;
	fo.fd = myfd;

	for (long i = 0; i < n; i++) {
		memset(msg, (int)i, sizeof(msg));
		if ((i & 7) == 1) {
			/* reply carries a file descriptor (TF_ACCEPT_FDS), as a buffer handle would */
			struct stat sb;
			int fd = -1;

			b_call(&b, 0, C_GETFD, TF_ACCEPT_FDS, msg, 8, NULL, 0, NULL, 0, &fd);
			if (fstat(fd, &sb))
				FAIL("binder: received fd is not open");
			close(fd);
			n_fd++;
		} else if ((i & 15) == 2) {
			b_call(&b, 0, C_PUTFD, 0, &fo, sizeof(fo), &off0, sizeof(off0), NULL, 0, NULL);
			n_put++;
		} else if ((i & 31) == 4) {
			/* pass a local binder object; the server calls it back before replying */
			b_call(&b, 0, C_CALLBACK, 0, &node, sizeof(node), &off0, sizeof(off0), NULL, 0, NULL);
			n_cb++;
		} else if ((i & 15) == 6) {
			b_call(&b, 0, C_ONEWAY, TF_ONE_WAY, msg, sizeof(msg), NULL, 0, NULL, 0, NULL);
			n_ow++;
		} else {
			if (b_call(&b, 0, C_PING, 0, msg, sizeof(msg), NULL, 0, back, sizeof(back), NULL) !=
				    sizeof(msg) ||
			    memcmp(msg, back, sizeof(msg)))
				FAIL("binder: ping reply");
		}
	}
	b_call(&b, 0, C_EXIT, 0, msg, 8, NULL, 0, stats, sizeof(stats), NULL);
	if (waitpid(pid, &st, 0) != pid || st)
		FAIL("binder server exit status 0x%x", st);
	m_end(&m, "binder", n);
	if (stats[0] != n_ow || stats[1] != n_cb)
		FAIL("binder: server saw %ld one-way and %ld callbacks, sent %ld and %ld", stats[0], stats[1], n_ow,
		     n_cb);
	printf("ANDTESTS binder ok n=%ld fd_in_reply=%ld fd_in_request=%ld callbacks=%ld oneway=%ld\n", n, n_fd,
	       n_put, n_cb, n_ow);
	close(b.fd);
	close(myfd);
	close(rp[0]);
}

int main(int argc, char **argv)
{
	int train = argc < 2 || strcmp(argv[1], "measure");
	static const char *nodes[] = { "/dev/binder", "/dev/hwbinder", "/dev/vndbinder", "/dev/ashmem",
				       "/dev/sw_sync", "/dev/ion" };

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (unsigned i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++)
		printf("ANDTESTS node %s %s\n", nodes[i], access(nodes[i], F_OK) ? "absent" : "present");
	if (!train) {
		perf_k = perf_open(1, 0);
		perf_u = perf_open(0, 1);
		printf("ANDTESTS perf kernel_fd=%d user_fd=%d\n", perf_k, perf_u);
	}
	for (int pass = 1; pass <= (train ? 1 : 2); pass++) {
		t_binder(train ? 300000 : 20000);
		t_ashmem(train ? 20000 : 2000);
		t_sync(train ? 50000 : 5000);
	}
	if (access("/dev/ion", F_OK))
		printf("ANDTESTS SKIP ion: no /dev/ion (the msm ION driver did not probe on this machine)\n");
	else
		printf("ANDTESTS SKIP ion: /dev/ion exists but this program has no ION test\n");
	printf("ANDTESTS DONE\n");
	return 0;
}
