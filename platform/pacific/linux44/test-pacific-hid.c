// SPDX-License-Identifier: GPL-2.0-only
// Run alongside probe-hid.h. Only synthetic packets and a simulated clock.
// cc -std=gnu11 -Wall -Wextra -Werror -O2 -I../../../input test-pacific-hid.c \
//    ../../../input/pad.c ../../../input/gamepad.c -lm -lz -o /tmp/hid-test
#include <assert.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
static int64_t clock_ms;
static int64_t bt_now(void) { return clock_ms; }
static int fake_poll(struct pollfd *p, int count, int timeout);
static ssize_t fake_send(int fd, const void *p, size_t n, int flags);
static ssize_t fake_recv(int fd, void *p, size_t n, int flags);
#define report(...) ((void)printf(__VA_ARGS__), (void)puts(""))
#define poll fake_poll
#define send fake_send
#define recv fake_recv
#include "probe-hid.h"

enum fixture { FULL_INPUT, SHORT_INPUT, BAD_CRC, STATIC_TICKS, CABLE_PULL, FAILED_STOP };
static enum fixture mode;
static unsigned sample_number, setup, seq, fade, led, pulse, stop, stop_attempts, get;
static int64_t pulse_ms;
static const uint8_t example[BT_SIZE+1] = {
    // Existing input/test.c DualSense fixture with the HIDP header restored.
    0xa1, 0x31, [3]=0,255,127,128,32,224,2,0x23,0x95,0xff,
    [18]=0,128,255,127,1,0,0,0,0,32, [30]=0xab,0xcd,0x34,0x12,
    [35]=128, [39]=128, [75]=0x8c,0x70,0x7e,0x1c
};

static void seal(uint8_t *p, size_t n)
{
    uint32_t crc = (uint32_t)crc32(0,p,(unsigned)n-4);
    memcpy(p+n-4,&crc,4);
}

static int fake_poll(struct pollfd *p, int count, int timeout)
{
    assert(count == 2 && p[0].fd == 4 && p[1].fd == 5 && timeout >= 0);
    clock_ms += timeout < 4 ? timeout : 4;
    p[0].revents = !sample_number ? POLLIN : 0;
    p[1].revents = mode == CABLE_PULL && pulse ? POLLHUP : POLLIN;
    return 1 + !!p[0].revents;
}

static ssize_t fake_recv(int fd, void *buf, size_t n, int flags)
{
    uint8_t *p = buf;
    assert(n >= sizeof(example) && !flags);
    if (fd == 4) {
        memset(buf,0,42);
        p[0]=0xa3; p[1]=5;
        seal(p,42);
        return 42;
    }
    ++sample_number;
    assert(fd == 5);
    if (mode == SHORT_INPUT) {
        memset(p,0,11);
        p[0]=0xa1; p[1]=1;
        return 11;
    }
    memcpy(p,example,sizeof(example));
    if (mode != STATIC_TICKS) p[31] += sample_number;
    seal(p,sizeof(example));
    if (mode == BAD_CRC) p[70]^=1;
    return sizeof(example);
}

static ssize_t fake_send(int fd, const void *buf, size_t n, int flags)
{
    const uint8_t *p = buf;
    assert(flags == MSG_NOSIGNAL);
    if (fd == 4) {
        assert(n == 2 && p[0] == 0x43 && p[1] == 5);
        ++get;
        return 2;
    }
    assert(fd == 5 && n == BT_SIZE+1 && p[0] == 0xa2 && p[1] == 0x31);
    assert(p[2] == ((seq++ & 15) << 4) && p[3] == 0x10);
    uint32_t crc;
    memcpy(&crc,p+n-4,4);
    assert(crc == (uint32_t)crc32(0,p,(unsigned)n-4));
    const uint8_t *c = p+4;
    if (c[0]) {
        assert(c[0] == 3 && c[2] == c[3]);
        if (c[2]) {
            assert(c[2] == 28 && led);
            ++pulse;
            pulse_ms = clock_ms;
        } else {
            ++stop_attempts;
            if (mode == FAILED_STOP && stop_attempts == 1) { errno=EAGAIN; return -1; }
            assert(pulse && clock_ms-pulse_ms <= 124);
            ++stop;
        }
    } else if (c[38]) {
        assert(c[38] == 2 && c[41] == 2 && sample_number >= 3);
        ++fade;
    } else if (c[1]) {
        assert(fade && c[1] == 4 && !c[44] && c[45] == 200 && c[46] == 255 && clock_ms >= 3100);
        ++led;
    } else {
        assert(!setup && !sample_number);
        ++setup;
    }
    return (ssize_t)n;
}

static void run(enum fixture which)
{
    mode=which;
    clock_ms=100;
    sample_number=setup=seq=fade=led=pulse=stop=stop_attempts=get=0;
    hid_stream(4,5);
    assert(clock_ms <= 12100 && setup == 1 && get == 1);
    if (which != CABLE_PULL) assert(clock_ms == 12100);
    if (which == FULL_INPUT || which == CABLE_PULL || which == FAILED_STOP) {
        assert(fade == 1 && led == 1 && pulse == 1 && stop == 1);
        assert(stop_attempts == 1 + (which == FAILED_STOP));
    } else assert(!(fade || led || pulse || stop));
}

int main(void)
{
    (void)&probe_hid;
    (void)&probe_hid_listen;
    struct hid_l2addr p = {.family=HID_BT_FAMILY, .addr={1,2,3,4,5,6}};
    uint8_t peer[6]={1,2,3,4,5,6};
    assert(hid_same_peer(&p,sizeof(p),peer));
    assert(!hid_same_peer(&p,sizeof(p)-1,peer));
    p.type=1;
    assert(!hid_same_peer(&p,sizeof(p),peer));
    p.type=0;
    ++p.addr[1];
    assert(!hid_same_peer(&p,sizeof(p),peer));
    struct hid_data s={0};
    uint8_t compact[12]={0xa1,0x01};
    assert(!hid_parse(&s,compact,11,0) && s.simple == 1);
    assert(!hid_parse(&s,compact,12,0) && s.simple == 1);
    compact[0]=0xa2;
    assert(!hid_parse(&s,compact,11,0) && s.simple == 1);
    compact[0]=0xa1; compact[1]=0x31;
    assert(!hid_parse(&s,compact,11,0) && s.simple == 1);
    assert(s.invalid == 3 && !s.valid && !s.fresh);
    s=(struct hid_data){0};
    assert(hid_parse(&s,example,sizeof(example),100));
    assert(s.valid == 1 && s.buttons == 0x7952 && s.sticks == 1 && s.triggers == 3 && s.hat);
    assert(s.peak_gyro == 32768 && s.peak_accel == 8192 && !s.contacts);
    uint8_t raw[sizeof(example)];
    memcpy(raw,example,sizeof(raw));
    raw[10]=8; raw[11]=raw[12]=0;
    raw[35]=0; raw[36]=25; raw[55]=0x17;
    seal(raw,sizeof(raw));
    assert(hid_parse(&s,raw,sizeof(raw),104));
    raw[10]|=0x20; raw[36]=40;
    seal(raw,sizeof(raw));
    assert(hid_parse(&s,raw,sizeof(raw),112));
    assert(s.contacts == 2 && s.touch_moves == 1 && s.rising == (1u<<CROSS) && s.max_gap == 8);
    assert(s.power_state == 1 && s.battery_code == 7 && (s.held & (1u<<CROSS)));
    raw[5]^=1;
    assert(!hid_parse(&s,raw,sizeof(raw),116));
    assert(s.invalid == 1 && s.valid == 3);
    for (unsigned i=0; i<sizeof(raw); ++i) assert(!hid_parse(&s,raw,i,116));
    run(FULL_INPUT);
    run(BAD_CRC);
    run(SHORT_INPUT);
    run(STATIC_TICKS);
    run(CABLE_PULL);
    run(FAILED_STOP);
    puts("Synthetic DualSense HID tests passed.");
}
