#!/bin/sh
# Exercise the actual one-shot RAM IMU state machine with synthetic registers
# and IRQ samples. No ADB, sensor access or changes to the kernel tree.
set -eu
inc="${1:?expected patched kernel root}/include/uapi/linux/oculus"
src=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-imu.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
if [ "$(uname)" = Darwin ]; then
    mkdir "$tmp/linux"
    cat > "$tmp/linux/types.h" <<'C'
#pragma once
#include <stdint.h>
typedef uint8_t __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef uint64_t __u64;
C
fi
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static int mock_ioctl(int fd, unsigned long request, void *arg);
static int mock_close(int fd) { assert(fd == 47); return 0; }
static char msg[256];
static void report(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
}
#define ioctl(fd, req, arg) mock_ioctl(fd, req, arg)
#define usleep(usec) ((void)(usec))
#define close(fd) mock_close(fd)
#include "probe-imu.h"

static unsigned char regs[256], initial[256];
static int mag, irq, writes, fault;
static int mock_ioctl(int fd, unsigned long request, void *arg)
{
    assert(fd == 47);
    // Native structs differ between I2C and SPI even when ioctl values match.
    if (request == MINI_SENSOR_IOC_INTR_SET_CFG || request == MINI_SENSOR_IOC_INTR_GET_CFG) {
        struct minisensor_interrupt_config *s = arg;
        struct lis2mdl_interrupt_config *m = arg;
        if (request == MINI_SENSOR_IOC_INTR_GET_CFG) {
            if (mag) m->mode = irq;
            else s->mode = irq;
        } else {
            irq = mag ? (int)m->mode : (int)s->mode;
            if (irq) {
                assert(irq == 1);
                if (mag) assert(m->range.reg == 0x64 && m->range.len == 10);
                else assert(s->range.reg == 2 && s->range.len == 7);
            }
        }
        return 0;
    }
    struct minisensor_reg_operation *s = arg;
    struct lis2mdl_reg_operation *m = arg;
    unsigned reg = mag ? m->reg : s->reg;
    unsigned char *v = mag ? m->buf : s->buf;
    assert((mag ? m->len : s->len) == 1);
    assert(reg < 256);
    if (request == MINI_SENSOR_IOC_REG_READ) *v = regs[reg];
    else {
        assert(request == MINI_SENSOR_IOC_REG_WRITE);
        assert(!irq);
        assert(mag ? reg >= 0x60 && reg <= 0x62 :
               reg >= 0x0f && reg <= 0x21 && reg != 0x14);
        regs[reg] = *v;
        if (++writes == fault) { errno = EIO; return -1; }
    }
    return 0;
}

static void exercise(struct imu_device d)
{
    mag = d.id == 0x40;
    // Force the arm bit to be clear and all other configured bits to differ.
    for (unsigned i=0; i<d.nctrl; ++i) {
        const struct imu_reg *r=d.ctrl+i;
        initial[r->addr] = (uint8_t)(r->value ^ r->mask);
    }
    initial[mag ? 0x4f : 0] = d.id;
    memcpy(regs, initial, sizeof(regs));
    // Reject busy devices and wrong identity before the first write.
    d.fd=47;
    irq=1; writes=0;
    assert(imu_start(&d) < 0 && !writes);
    irq=0;
    regs[mag ? 0x4f : 0] = 0;
    assert(imu_start(&d) < 0 && !writes);
    memcpy(regs, initial, sizeof(regs));
    for (fault=0; fault<=(int)d.nctrl; ++fault) {
        writes=0; d.fd=47;
        int rc=imu_start(&d);
        if (fault) assert(rc && !irq);
        else {
            assert(!rc && irq);
            for (unsigned i=0; i<d.nctrl; ++i) {
                const struct imu_reg *r=d.ctrl+i;
                assert(regs[r->addr] == r->value);
            }
        }
        imu_stop(&d);
        assert(!irq && d.fd == -1 && !d.armed && !d.dirty);
        assert(!memcmp(initial, regs, sizeof(regs)));
    }

    struct imu_stats stats = {0};
    struct minisensor_event evt = {.timestamp=5000000, .len=d.length};
    size_t h=mag ? sizeof(struct lis2mdl_event) : sizeof(evt);
    size_t len=h+evt.len;
    uint8_t buf[64]={0};
    memcpy(buf,&evt,h);
    imu_event(&d,&stats,buf,len,6000000,5500000);
    assert(!stats.n && !stats.bad);
    int16_t xyz[3]={-160,0,320};
    if (mag) memset(buf+h,0xee,4);
    memcpy(buf+h+(mag ? 4 : 0),xyz,sizeof(xyz));
    imu_event(&d,&stats,buf,len,5500000,1);
    assert(stats.n == 1 && stats.age[0] == 500000);
    assert(stats.xyz[0] == (d.id == 0xfa ? -10 : -160));
    imu_event(&d,&stats,buf,len,5500000,1);
    imu_event(&d,&stats,buf,h-1,5500000,1);
    imu_event(&d,&stats,buf,len-1,5500000,1);
    evt.timestamp += mag ? 10000000 : 1000000;
    memcpy(buf,&evt,h);
    memset(buf+h,0,d.length);
    imu_event(&d,&stats,buf,len,evt.timestamp-1,1);
    imu_event(&d,&stats,buf,len,evt.timestamp+50000,1);
    assert(stats.n == 2 && stats.changed == 1 && stats.bad == 4);
    assert(stats.gap[0] == (mag ? 10000000 : 1000000));
    imu_summary(&d,&stats);
    assert(strstr(msg,"irq_to_read_p50=50000 p95=500000"));
}
int main(void)
{
    (void)&probe_imu;
    exercise((struct imu_device){.name="gyro", .id=0x0f, .start=2, .length=7, .ctrl=imu_gyro, .nctrl=8});
    exercise((struct imu_device){.name="acc", .id=0xfa, .start=2, .length=7, .ctrl=imu_accel, .nctrl=8});
    exercise((struct imu_device){.name="mag", .id=0x40, .start=0x64, .length=10, .ctrl=imu_mag, .nctrl=3});
    puts("IMU register rollback, busy and ID guards, IRQ configuration, payload and timing tests passed.");
    return 0;
}
C
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -O2 -I"$src" -I"$tmp" -I"$inc" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
