// SPDX-License-Identifier: GPL-2.0-only
// One unprivileged reader for non-thermal telemetry in the 4.4 RAM lab.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static int64_t now(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts))
        exit(2);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int open_bcl(void) {
    DIR *dir = opendir("sys/devices/soc");
    if (!dir)
        return -1;
    int result = -1;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (!strstr(entry->d_name, "bcl"))
            continue;
        int fd = openat(dirfd(dir), entry->d_name, O_DIRECTORY | O_CLOEXEC | O_RDONLY);
        if (fd < 0)
            continue;
        if (faccessat(fd, "hotplug_status", R_OK, 0)) {
            close(fd);
            continue;
        }
        if (result >= 0) {
            close(fd);
            close(result);
            result = -1;
            break;
        }
        result = fd;
    }
    closedir(dir);
    return result;
}

static int value(int fd, char *dst, size_t size) {
    ssize_t n = pread(fd, dst, size - 1, 0);
    if (n < 1 || (size_t)n == size - 1)
        return -1;
    dst[n] = 0;
    dst[strcspn(dst, "\r\n")] = 0;
    return *dst ? 0 : -1;
}

static int irq(int fd) {
    char line[768];
    int count = 0;
    if (lseek(fd, 0, SEEK_SET) < 0)
        return -1;
    int copy = dup(fd);
    if (copy < 0)
        return -1;
    FILE *file = fdopen(copy, "r");
    if (!file) {
        close(copy);
        return -1;
    }
    while (fgets(line, sizeof(line), file)) {
        if (!strstr(line,"bcl_vbat_interrupt") && !strstr(line,"bcl_ibat_interrupt"))
            continue;
        line[strcspn(line,"\r\n")] = 0;
        printf("I %s\n", line);
        if (++count == 2)
            break;
    }
    fclose(file);
    return count == 2 ? 0 : -1;
}

// Keep the same emergency context as the separate BCL and IRQ streams.
static void alert(void) {
    FILE *f = fopen("data/pacific-pulse","r");
    if (!f)
        return;
    static char ring[40][1024];
    int n = 0;
    char line[1024];
    while (fgets(line,sizeof(line),f)) {
        if (strstr(line,"bcl_") || strstr(line,"thermal_") ||
            strstr(line,"hotplug") || strstr(line,"cpu_frequency_limit")) {
            line[strcspn(line,"\r\n")] = 0;
            snprintf(ring[n++ % 40], sizeof(line), "%s", line);
        }
    }
    fclose(f);
    for (int i = 0; i < 40 && i < n; ++i)
        printf("A %s\n",ring[(n > 40 ? n+i : i) % 40]);
}

int main(void) {
#ifndef HOST_READER_TEST
    struct utsname u;
    if (getuid() != 2000 || geteuid() != 2000 || uname(&u) ||
        strcmp(u.release, "4.4.302-pacific") || chdir("/") ||
        access("/dev/block/bootdevice", F_OK) == 0)
        return 2;
#endif
    int bcl = open_bcl();
    int gpu = open("sys/class/kgsl/kgsl-3d0", O_CLOEXEC|O_DIRECTORY|O_RDONLY);
    int interrupts = open("proc/interrupts", O_CLOEXEC|O_RDONLY);
    if (bcl < 0 || gpu < 0 || interrupts < 0)
        return 3;
    static const char *headers[] = {
        "mode", "type", "freq_max", "ibat_state", "vph_state",
        "hotplug_mask", "hotplug_soc_mask", "hotplug_status",
        "high_threshold_ua", "low_threshold_ua", "soc_low_thresh",
        "vph_high_thresh_uv", "vph_low_thresh_uv"
    };
    for (unsigned i = 0; i < sizeof headers/sizeof headers[0]; ++i) {
        char buf[128];
        int f = openat(bcl, headers[i], O_RDONLY|O_CLOEXEC);
        if (f < 0 || value(f,buf,sizeof buf))
            return 4;
        close(f);
        printf("H %s %s\n",headers[i], buf);
    }
    const struct channel {int dir; const char *name;} channels[] = {
        {AT_FDCWD,"proc/uptime"}, {bcl,"hotplug_status"}, {bcl,"vph_state"}, {bcl,"ibat_state"},
        {AT_FDCWD,"sys/devices/system/cpu/online"}, {gpu,"gpuclk"}, {gpu,"max_pwrlevel"},
        {gpu,"thermal_pwrlevel"}, {gpu,"min_pwrlevel"}, {gpu,"devfreq/warp_deadline"}
    };
    enum {COUNT=sizeof channels/sizeof channels[0]};
    int fds[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        fds[i] = openat(channels[i].dir,channels[i].name,O_RDONLY|O_CLOEXEC);
        if (fds[i] < 0) {
            fprintf(stderr, "open failed %s errno=%d\n",channels[i].name,errno);
            return 5;
        }
    }

    // One buffered write per sample. No process creation in the loop.
    char buf[COUNT][512];
    int64_t stop = now() + 380000000000LL;
    do {
        int64_t start = now();
        for (int i = 0; i < COUNT; ++i) {
            if (value(fds[i], buf[i], sizeof buf[i])) {
                fprintf(stderr,"read failed %s errno=%d\n",channels[i].name,errno);
                return 6;
            }
        }
        buf[0][strcspn(buf[0]," ")] = 0;
        printf("S %s %s %s %s %s\n",buf[0],buf[1],buf[2],buf[3],buf[4]);
        if (irq(interrupts))
            return 7;
        printf("C %s %s %s %s\n",buf[0],buf[5],buf[6],buf[7]);
        printf("T %s %s %s\n",buf[0],buf[8],buf[9]);
        if (strcmp(buf[1],"0") || strcmp(buf[4],"0-3"))
            alert();
        printf("P %" PRId64 " %" PRId64 "\n",start,now());
        if (fflush(stdout))
            return 8;
#ifdef HOST_READER_TEST
        break;
#else
        struct timespec interval = {0,445000000L};
        while (nanosleep(&interval,&interval) && errno == EINTR) {}
#endif
    } while (now() < stop);
    return 0;
}
