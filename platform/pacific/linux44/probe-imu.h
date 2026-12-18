// SPDX-License-Identifier: GPL-2.0-only
// Pacific EVT RAM init only. Include after declaring report(const char *, ...).
// No reset, PM script, FIFO, calibration, offset, trim or nonvolatile writes.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifndef __APPLE__
#include <sys/sysmacros.h>
#endif
#include <time.h>
#include <unistd.h>
#ifndef __user
#define __user
#endif
#include "minisensor.h"
#include "lis2mdl.h"

_Static_assert(sizeof(void *) == 8 && sizeof(struct minisensor_event) == 20 &&
               sizeof(struct lis2mdl_event) == 16, "native ARM64 sensor ABI");
enum { IMU_MS = 1500, IMU_MAX = 2048 };
struct imu_reg { uint8_t addr, value, mask; };
struct imu_device {
    const char *name;
    uint8_t id, start, length;
    const struct imu_reg *ctrl;
    unsigned nctrl;
    uint8_t saved[8];
    unsigned dirty;
    int fd, armed;
};

// Reproduce volatile controls observed with imu-settings.c during stock
// tracking. Preserve unrelated bits, including gyro BW's read-only bit 7.
// The last setting on each device enables the data-ready pin.
static const struct imu_reg imu_gyro[] = {
    {0x11,0,0xa0}, {0x0f,0,7}, {0x10,2,7}, {0x13,0,0xc0},
    {0x16,1,3}, {0x18,1,1}, {0x21,0,0x0f}, {0x15,0x80,0x80}
};
static const struct imu_reg imu_accel[] = {
    {0x11,0,0xe0}, {0x0f,3,0x0f}, {0x10,0x0e,0x1f}, {0x13,0,0xc0},
    {0x20,5,0x0f}, {0x1a,0x80,0x80}, {0x21,0,0x0f}, {0x17,0x10,0x10}
};
static const struct imu_reg imu_mag[] = {
    {0x60,0x8c,0x9f}, {0x61,2,2}, {0x62,0x11,0x11}
};

static uint64_t imu_time(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

static int imu_open(const char *name)
{
    char path[96], buf[32];
    snprintf(path, sizeof(path), "/sys/class/misc/%s/dev", name);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) { errno = EIO; return -1; }
    buf[n] = 0;
    unsigned maj, min;
    if (sscanf(buf, "%u:%u", &maj, &min) != 2 || maj != 10 || min > 255) {
        errno = ENODEV;
        return -1;
    }
    snprintf(path, sizeof(path), "/dev/probe-%s", name);
    if (mknod(path, S_IFCHR | 0600, makedev(maj, min))) return -1;
    fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    int err = errno;
    unlink(path);
    errno = err;
    return fd;
}

static int imu_io(struct imu_device *d, int wr, uint8_t reg, uint8_t *v)
{
    if (d->id == 0x40) {
        struct lis2mdl_reg_operation m = {.reg=reg, .len=1, .buf=v};
        return ioctl(d->fd, wr ? LIS2MDL_IOC_REG_WRITE : LIS2MDL_IOC_REG_READ, &m);
    }
    struct minisensor_reg_operation s = {.reg=reg, .len=1, .buf=v};
    return ioctl(d->fd, wr ? MINI_SENSOR_IOC_REG_WRITE : MINI_SENSOR_IOC_REG_READ, &s);
}

static int imu_irq(struct imu_device *d, int set, int enable)
{
    int mode;
    if (d->id == 0x40) {
        struct lis2mdl_interrupt_config m = {0};
        if (enable) {
            m.mode = LIS2MDL_INTR_READ_RANGE;
            m.range.reg = d->start;
            m.range.len = d->length;
        }
        if (ioctl(d->fd, set ? LIS2MDL_IOC_INTR_SET_CFG : LIS2MDL_IOC_INTR_GET_CFG, &m) < 0)
            return -1;
        mode = m.mode;
    } else {
        struct minisensor_interrupt_config s = {0};
        if (enable) {
            s.mode = MINI_SENSOR_INTR_READ_FIXED_RANGE;
            s.range.reg = d->start;
            s.range.len = d->length;
        }
        if (ioctl(d->fd, set ? MINI_SENSOR_IOC_INTR_SET_CFG : MINI_SENSOR_IOC_INTR_GET_CFG, &s) < 0)
            return -1;
        mode = s.mode;
    }
    if (!set && mode != 0) { errno = EBUSY; return -1; }
    return 0;
}

static void imu_stop(struct imu_device *d)
{
    if (d->fd < 0) return;
    if (d->armed && imu_irq(d, 1, 0))
        report("IMU %s disarm errno=%d", d->name, errno);
    d->armed = 0;
    while (d->dirty) {
        unsigned i = --d->dirty;
        const struct imu_reg *r = d->ctrl + i;
        if ((d->saved[i] ^ r->value) & r->mask) {
            if (imu_io(d, 1, r->addr, d->saved + i))
                report("IMU %s restore reg=%02x errno=%d", d->name, r->addr, errno);
            usleep(500);
        }
    }
    close(d->fd);
    d->fd = -1;
}

static int imu_start(struct imu_device *d)
{
    uint8_t id = 0;
    if (d->fd < 0 || imu_irq(d, 0, 0) ||
        imu_io(d, 0, d->id == 0x40 ? 0x4f : 0, &id)) {
        report("IMU %s unavailable errno=%d", d->name, errno);
        return -1;
    }
    if (id != d->id || d->nctrl > sizeof(d->saved)) {
        report("IMU %s unexpected WHO_AM_I=%02x", d->name, id);
        return -1;
    }
    // Take a complete snapshot before changing anything.
    for (unsigned i = 0; i < d->nctrl; ++i)
        if (imu_io(d, 0, d->ctrl[i].addr, d->saved + i)) {
            report("IMU %s read reg=%02x errno=%d", d->name, d->ctrl[i].addr, errno);
            return -1;
        }
    for (unsigned i = 0; i < d->nctrl; ++i) {
        const struct imu_reg *r = d->ctrl + i;
        uint8_t v = (d->saved[i] & ~r->mask) | (r->value & r->mask);
        if (v == d->saved[i]) continue;
        d->dirty = i + 1;
        if (imu_io(d, 1, r->addr, &v)) {
            report("IMU %s write reg=%02x errno=%d", d->name, r->addr, errno);
            return -1;
        }
        usleep(i == 0 ? 35000 : 500);
        uint8_t got = 0;
        if (imu_io(d, 0, r->addr, &got) || ((got ^ v) & r->mask)) {
            report("IMU %s verify reg=%02x wanted=%02x got=%02x", d->name, r->addr, v, got);
            return -1;
        }
    }
    if (imu_irq(d, 1, 1)) {
        report("IMU %s enable errno=%d", d->name, errno);
        return -1;
    }
    d->armed = 1;
    report("IMU %s id=%02x register=%02x bytes=%u armed", d->name, id, d->start, d->length);
    return 0;
}

struct imu_stats {
    uint64_t prev, age[IMU_MAX], gap[IMU_MAX];
    unsigned n, changed, bad, fences;
    int16_t xyz[3];
    int64_t sums[3];
};

static void imu_event(const struct imu_device *d, struct imu_stats *s,
                      const uint8_t *buf, size_t got, uint64_t now, uint64_t start)
{
    struct minisensor_event e = {0};
    size_t hdr = d->id == 0x40 ? sizeof(struct lis2mdl_event) : sizeof(e);
    if (got < hdr) { ++s->bad; return; }
    memcpy(&e, buf, hdr);
    if (e.len != got - hdr || e.type > minisensor_event_pm_resume_fence) {
        ++s->bad;
        return;
    }
    if (e.type) { ++s->fences; return; }
    if (e.len != d->length || e.timestamp > now || e.timestamp <= s->prev ||
        s->n >= IMU_MAX) { ++s->bad; return; }
    if (e.timestamp < start) return;
    // Both chips and the host use little-endian XYZ. The accelerometer
    // stores 12-bit values in the high bits. Discard the new-data flags.
    int16_t xyz[3];
    // LIS2MDL's stock ten-byte burst starts at 0x64. Skip threshold,
    // interrupt source and status. OUTX_L through OUTZ_H occupy 0x68..0x6d.
    memcpy(xyz, buf + hdr + (d->id == 0x40 ? 4 : 0), sizeof(xyz));
    for (unsigned i = 0; i < 3; ++i) {
        if (d->id == 0xfa) xyz[i] >>= 4;
        s->sums[i] += xyz[i];
    }
    if (s->n) {
        s->gap[s->n - 1] = e.timestamp - s->prev;
        if (memcmp(s->xyz, xyz, sizeof(xyz))) ++s->changed;
    }
    memcpy(s->xyz, xyz, sizeof(xyz));
    s->prev = e.timestamp;
    s->age[s->n++] = now - e.timestamp;
}

static int imu_cmp(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void imu_summary(const struct imu_device *d, struct imu_stats *s)
{
    int xyz[3] = {0};
    for (unsigned i = 0; i < 3 && s->n; ++i) xyz[i] = (int)(s->sums[i] / s->n);
    unsigned expected = d->id == 0x40 ? IMU_MS / 10 : IMU_MS;
    int ok = s->n >= expected * 9 / 10 && s->n <= expected * 11 / 10 &&
        s->changed && !s->bad && !s->fences;
    report("IMU %s %s %ums n=%u changed=%u bad=%u pm=%u mean_xyz=%d,%d,%d",
           d->name, ok ? "DATA" : "CHECK", IMU_MS, s->n, s->changed, s->bad,
           s->fences, xyz[0], xyz[1], xyz[2]);
    if (s->n < 2) return;
    qsort(s->gap, s->n - 1, sizeof(uint64_t), imu_cmp);
    qsort(s->age, s->n, sizeof(uint64_t), imu_cmp);
    report("IMU %s ns interval_p50=%llu irq_to_read_p50=%llu p95=%llu p99=%llu max=%llu",
           d->name, (unsigned long long)s->gap[(s->n - 2) / 2],
           (unsigned long long)s->age[(s->n - 1) / 2],
           (unsigned long long)s->age[(s->n * 95 - 1) / 100],
           (unsigned long long)s->age[(s->n * 99 - 1) / 100],
           (unsigned long long)s->age[s->n - 1]);
}

static void probe_imu(void)
{
    struct imu_device dev[] = {
        {.name="bmi055-gyro", .id=0x0f, .start=2, .length=7, .ctrl=imu_gyro, .nctrl=8},
        {.name="bmi055-accel", .id=0xfa, .start=2, .length=7, .ctrl=imu_accel, .nctrl=8},
        {.name="lis2mdl", .id=0x40, .start=0x64, .length=10, .ctrl=imu_mag, .nctrl=3},
    };
    enum { N = sizeof(dev)/sizeof(dev[0]) };
    static struct imu_stats stats[N];
    struct pollfd fds[N];
    memset(stats, 0, sizeof(stats));
    int active = 0;
    for (int i = 0; i < N; ++i) {
        struct imu_device *d = dev + i;
        d->fd = imu_open(d->name);
        if (imu_start(d)) imu_stop(d);
        else ++active;
        fds[i] = (struct pollfd){.fd=d->fd, .events=POLLIN};
    }

    // One reader, all sensors concurrent. Ignore samples during warmup.
    uint64_t t0 = imu_time();
    uint64_t start = t0 + 100000000, stop = start + IMU_MS * 1000000ULL;
    for (unsigned iter = 0; t0 && active && iter < 30000; ++iter) {
        uint64_t now = imu_time();
        if (!now || now >= stop) break;
        int rc = poll(fds, N, (int)((stop - now + 999999) / 1000000));
        if (rc < 0 && errno == EINTR) continue;
        if (rc <= 0) break;
        for (int i = 0; i < N; ++i) {
            if (!fds[i].revents) continue;
            uint8_t buf[512];
            ssize_t got = read(fds[i].fd, buf, sizeof(buf));
            if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (got <= 0) {
                ++stats[i].bad;
                fds[i].fd = -1;
                --active;
                continue;
            }
            imu_event(dev + i, stats + i, buf, (size_t)got, imu_time(), start);
        }
    }
    for (int i = 0; i < N; ++i) imu_stop(dev + i);
    for (int i = 0; i < N; ++i) imu_summary(dev + i, stats + i);
}
