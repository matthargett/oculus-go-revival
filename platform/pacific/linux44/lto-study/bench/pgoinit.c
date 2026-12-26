/*
 * PGO training wrapper, run as /init of the training initramfs.
 *
 * Resets the kernel's PGO counters, runs /bench (the unchanged benchmark
 * binary) as a child that is not allowed to power the machine off, waits for
 * its "BENCH DONE" line, then copies /sys/kernel/debug/pgo/vmlinux.profraw to
 * the raw block device /dev/vda (16-byte header: "PGOPROF\0", u64 length).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/capability.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>

static void die(const char *what)
{
	printf("PGOINIT FAIL %s errno=%d\n", what, errno);
	sync();
	reboot(RB_POWER_OFF);
	for (;;) pause();
}

int main(void)
{
	int fd, p[2], out;
	pid_t pid;
	char line[512];
	FILE *f;
	static char buf[1 << 16];
	uint64_t total = 0;
	ssize_t n;
	struct { char magic[8]; uint64_t len; } hdr = { "PGOPROF", 0 };

	mkdir("/dev", 0755);
	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
	fd = open("/dev/console", O_RDWR);
	if (fd < 0)
		fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
	setvbuf(stdout, NULL, _IONBF, 0);
	mkdir("/sys", 0755);
	mkdir("/sys/kernel", 0755);
	mkdir("/sys/kernel/debug", 0755);
	if (mount("debugfs", "/sys/kernel/debug", "debugfs", 0, NULL))
		die("mount debugfs");
	printf("PGOINIT START\n");

	fd = open("/sys/kernel/debug/pgo/reset", O_WRONLY);
	if (fd < 0 || write(fd, "1", 1) != 1)
		die("reset");
	close(fd);
	printf("PGOINIT counters reset\n");

	if (pipe(p))
		die("pipe");
	pid = fork();
	if (pid < 0)
		die("fork");
	if (!pid) {
		if (prctl(PR_CAPBSET_DROP, CAP_SYS_BOOT, 0, 0, 0))
			_exit(111);
		dup2(p[1], 1);
		close(p[0]);
		close(p[1]);
		execl("/bench", "/bench", (char *)NULL);
		_exit(112);
	}
	close(p[1]);
	f = fdopen(p[0], "r");
	while (f && fgets(line, sizeof(line), f)) {
		printf("%s", line);
		if (!strncmp(line, "BENCH DONE", 10))
			break;
	}
	if (!f || strncmp(line, "BENCH DONE", 10))
		die("bench did not finish");

	fd = open("/sys/kernel/debug/pgo/vmlinux.profraw", O_RDONLY);
	if (fd < 0)
		die("open profraw");
	out = open("/dev/vda", O_WRONLY);
	if (out < 0)
		die("open /dev/vda");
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
	printf("PGOINIT DUMP bytes=%llu\n", (unsigned long long)total);
	sync();
	reboot(RB_POWER_OFF);
	for (;;) pause();
	return 0;
}
