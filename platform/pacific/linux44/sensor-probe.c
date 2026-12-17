/*
 * Passive Pacific sensor timing probe. Run as a second reader while the
 * normal sensor service is active. Never set registers or IRQ configuration.
 * Latency includes SPI/I2C transfer, FIFO delivery and scheduling this reader.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef __user
#define __user
#endif
#include "minisensor.h"
#include "lis2mdl.h"

_Static_assert(sizeof(void *) == 8, "run the native 64-bit probe");
_Static_assert(offsetof(struct minisensor_event, data) == 20, "SPI ABI");
_Static_assert(offsetof(struct lis2mdl_event, data) == 16, "I2C ABI");
_Static_assert(MINI_SENSOR_IOC_INTR_GET_CFG == 0x800c4c03U, "SPI ioctl");
_Static_assert(LIS2MDL_IOC_INTR_GET_CFG == 0x800c4c03U, "I2C ioctl");

enum { MAX_SAMPLES = 65536, NS_PER_MS = 1000000 };
static uint64_t ages[MAX_SAMPLES], gaps[MAX_SAMPLES];

static uint64_t now_ns(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        perror("clock_gettime");
        exit(1);
    }
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static int compare_ns(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void report(const char *metric, uint64_t *values, unsigned n)
{
    if (!n)
        return;
    qsort(values, n, sizeof(*values), compare_ns);
    printf("%s_us n=%u p50=%.1f p95=%.1f p99=%.1f max=%.1f\n", metric, n,
           values[(n * 50 - 1) / 100] / 1e3, values[(n * 95 - 1) / 100] / 1e3,
           values[(n * 99 - 1) / 100] / 1e3, values[n - 1] / 1e3);
}

static int observe(int fd, int mag)
{
    struct minisensor_interrupt_config spi = { 0 };
    struct lis2mdl_interrupt_config i2c = { 0 };
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    unsigned count = 0, intervals = 0, fences = 0;
    uint64_t previous = 0;
    if ((mag ? ioctl(fd, LIS2MDL_IOC_INTR_GET_CFG, &i2c)
             : ioctl(fd, MINI_SENSOR_IOC_INTR_GET_CFG, &spi)) < 0) {
        perror("INTR_GET_CFG");
        return 1;
    }
    if (mag ? i2c.mode == LIS2MDL_INTR_DISABLED : spi.mode == MINI_SENSOR_INTR_DISABLED) {
        fprintf(stderr, "IRQ disabled. Start a tracking workload first.\n");
        return 77;
    }

    uint64_t until = now_ns() + 10000ULL * NS_PER_MS;
    while (count < MAX_SAMPLES) {
        uint64_t t = now_ns();
        if (t >= until)
            break;
        int ready = poll(&pfd, 1, (int)((until - t + NS_PER_MS - 1) / NS_PER_MS));
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0) {
            perror("poll");
            return 1;
        }
        if (!ready)
            break;
        if (!(pfd.revents & POLLIN)) {
            fprintf(stderr, "sensor poll flags %#x\n", pfd.revents);
            return 1;
        }

        /* Leave room for the stock 3.18 driver's strict length check. */
        uint8_t bytes[512];
        ssize_t got = read(fd, bytes, sizeof(bytes));
        if (got < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (got < 0) {
            perror("read");
            return 1;
        }
        uint64_t received = now_ns();
        struct minisensor_event header = { 0 };
        size_t size = mag ? sizeof(struct lis2mdl_event) : sizeof(header);
        if ((size_t)got < size) {
            fprintf(stderr, "short sensor header (%zd)\n", got);
            return 1;
        }
        /* Both packed events begin with timestamp, type, length. */
        memcpy(&header, bytes, size);
        if (!header.len || header.len != (size_t)got - size ||
            header.type > minisensor_event_pm_resume_fence) {
            fprintf(stderr, "invalid sensor event (%zd bytes)\n", got);
            return 1;
        }
        if (header.type != minisensor_event_data) {
            previous = 0;
            ++fences;
            continue;
        }
        uint64_t stamp = header.timestamp;
        if (!stamp || stamp > received || stamp <= previous) {
            fprintf(stderr, "non-monotonic or future timestamp %" PRIu64 "\n", stamp);
            return 1;
        }
        ages[count++] = received - stamp;
        if (previous)
            gaps[intervals++] = stamp - previous;
        previous = stamp;
    }
    printf("data=%u pm_fences=%u\n", count, fences);
    report("irq_to_reader", ages, count);
    report("irq_interval", gaps, intervals);
    return count < 2;
}

int main(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "/dev/lsm6dsl") &&
                      strcmp(argv[1], "/dev/bmi055-accel") &&
                      strcmp(argv[1], "/dev/bmi055-gyro") &&
                      strcmp(argv[1], "/dev/lis2mdl"))) {
        fprintf(stderr, "usage: %s /dev/{lsm6dsl|bmi055-accel|bmi055-gyro|lis2mdl}\n", argv[0]);
        return 2;
    }
    int fd = open(argv[1], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        perror(argv[1]);
        return 1;
    }
    int status = observe(fd, !strcmp(argv[1], "/dev/lis2mdl"));
    close(fd);
    return status;
}
