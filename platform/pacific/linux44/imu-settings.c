// SPDX-License-Identifier: GPL-2.0-only
// Read only. Run as a second reader while the stock tracking service is active.
// Sample identity and volatile control registers only, never data/status or OTP.
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#ifndef __user
#define __user
#endif
#include "minisensor.h"
#include "lis2mdl.h"

static int controls(const char *file, const uint8_t *regs, unsigned count, int mag)
{
    int fd = open(file, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        perror(file);
        return 1;
    }
    struct minisensor_interrupt_config irq = {0};
    struct lis2mdl_interrupt_config i2c = {0};
    int rc = mag ? ioctl(fd, LIS2MDL_IOC_INTR_GET_CFG, &i2c)
                 : ioctl(fd, MINI_SENSOR_IOC_INTR_GET_CFG, &irq);
    if (rc < 0) {
        perror(file);
        close(fd);
        return 1;
    }
    printf("%s mode=%d start=%02x len=%u", file, mag ? (int)i2c.mode : (int)irq.mode,
           mag ? i2c.range.reg : irq.range.reg, mag ? i2c.range.len : irq.range.len);
    if (!mag && irq.mode == MINI_SENSOR_INTR_READ_FIFO)
        printf(" status=%02x mask=%02x shift=%d mult=%d data=%02x", irq.fifo.status_reg,
                irq.fifo.len_mask, irq.fifo.len_right_shift, irq.fifo.len_multiplier, irq.fifo.data_reg);
    for (unsigned i = 0; i < count; i++) {
        uint8_t v = 0;
        struct lis2mdl_reg_operation m = {.reg = regs[i], .len = 1, .buf = &v};
        struct minisensor_reg_operation s = {.reg = regs[i], .len = 1, .buf = &v};
        if ((mag ? ioctl(fd, LIS2MDL_IOC_REG_READ, &m)
                 : ioctl(fd, MINI_SENSOR_IOC_REG_READ, &s)) < 0) {
            perror(file);
            close(fd);
            return 1;
        }
        printf(" %02x=%02x", regs[i], v);
    }
    puts("");
    close(fd);
    return 0;
}
int main(void)
{
    const uint8_t g[] = {0, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x15, 0x16, 0x18, 0x21, 0x3d, 0x3e};
    const uint8_t a[] = {0, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x17, 0x1a, 0x20, 0x21, 0x3e};
    const uint8_t m[] = {0x4f, 0x60, 0x61, 0x62, 0x63};
    int rc = controls("/dev/bmi055-gyro", g, sizeof(g), 0);
    rc |= controls("/dev/bmi055-accel", a, sizeof(a), 0);
    rc |= controls("/dev/lis2mdl", m, sizeof(m), 1);
    return rc;
}
