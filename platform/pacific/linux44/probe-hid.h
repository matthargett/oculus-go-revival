// SPDX-License-Identifier: GPL-2.0-only
// RAM-only DualSense diagnostic after successful MGMT pairing to one selected peer.
// No persistent pairing information, addresses, keys or packet contents in logs.
// HIDP over encrypted BR/EDR sockets. The kernel owns all HCI and ACL framing.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include "gamepad.h"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error This probe uses little-endian PSMs and Sony reports
#endif

// Linux 4.4 include/net/bluetooth/{bluetooth,l2cap}.h and include/linux/socket.h.
// These declarations avoid a dependency on the BlueZ userspace headers.
struct hid_l2addr {
    uint16_t family, psm;
    uint8_t addr[6];
    uint16_t cid;
    uint8_t type;
};
struct hid_security { uint8_t level, key_size; };
_Static_assert(sizeof(struct hid_l2addr) == 14 && sizeof(struct hid_security) == 2,
               "Linux L2CAP ABI");
enum { HID_BT_FAMILY=31, HID_SOL_BT=274, HID_SECURITY=4, HID_MEDIUM=2,
       HID_CONTROL=0x11, HID_INTERRUPT=0x13, HID_DURATION_MS=12000 };
static int hid_listeners[2] = {-1, -1};

static int hid_nonblock(int fd)
{
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0)
        return -errno;
    return 0;
}

static int hid_socket(void)
{
    int fd = socket(HID_BT_FAMILY, SOCK_SEQPACKET, 0);
    if (fd < 0) return -errno;
    const struct hid_security security = {.level=HID_MEDIUM};
    int rc = hid_nonblock(fd);
    if (!rc && setsockopt(fd, HID_SOL_BT, HID_SECURITY, &security, sizeof(security)) < 0)
        rc = -errno;
    if (rc) { close(fd); return rc; }
    return fd;
}

static void probe_hid_close(void)
{
    for (int i=0; i<2; ++i) {
        if (hid_listeners[i] >= 0) close(hid_listeners[i]);
        hid_listeners[i] = -1;
    }
}

static int probe_hid_listen(void)
{
    probe_hid_close();
    for (int i=0; i<2; ++i) {
        struct hid_l2addr local = {.family=HID_BT_FAMILY, .psm=i ? HID_INTERRUPT : HID_CONTROL};
        int fd = hid_socket();
        hid_listeners[i] = fd;
        if (fd < 0 || bind(fd, (struct sockaddr *)&local, sizeof(local)) || listen(fd, 2)) {
            int rc = fd < 0 ? fd : -errno;
            probe_hid_close();
            return rc;
        }
    }
    return 0;
}

static int hid_same_peer(const struct hid_l2addr *p, socklen_t n, const uint8_t peer[6])
{
    return n == sizeof(*p) && p->family == HID_BT_FAMILY && !p->type &&
           memcmp(p->addr, peer, sizeof(p->addr)) == 0;
}

static int hid_check_peer(int fd, const uint8_t peer[6])
{
    struct hid_l2addr p = {0};
    socklen_t len = sizeof(p);
    if (getpeername(fd, (struct sockaddr *)&p, &len) < 0) return -errno;
    if (!hid_same_peer(&p, len, peer)) return -EPERM;
    struct hid_security sec = {0};
    len = sizeof(sec);
    if (getsockopt(fd, HID_SOL_BT, HID_SECURITY, &sec, &len) < 0) return -errno;
    return len == sizeof(sec) && sec.level >= HID_MEDIUM ? 0 : -EACCES;
}

// Give a controller-initiated link first choice. When starting a connection
// ourselves, still accept a late incoming channel if the outgoing one loses.
static int hid_channel(const uint8_t peer[6], int index, int64_t deadline)
{
    int pending = -1, attempted = 0, failure = -ETIMEDOUT;
    int64_t initiate = bt_now() + 15;
    struct hid_l2addr dst = {.family=HID_BT_FAMILY, .psm=index ? HID_INTERRUPT : HID_CONTROL};
    memcpy(dst.addr, peer, 6);
    for (;;) {
        int64_t now = bt_now();
        if (now >= deadline) break;
        if (!attempted && now >= initiate) {
            attempted = 1;
            pending = hid_socket();
            if (pending < 0) return pending;
            if (!connect(pending, (struct sockaddr *)&dst, sizeof(dst))) {
                failure = hid_check_peer(pending, peer);
                if (!failure) return pending;
                break;
            }
            if (errno != EINPROGRESS) {
                failure = -errno;
                close(pending);
                pending = -1;
            }
        }
        struct pollfd polls[] = {{hid_listeners[index], POLLIN, 0}, {pending, POLLOUT, 0}};
        int64_t until = !attempted && initiate < deadline ? initiate : deadline;
        int rc = poll(polls, 2, (int)(until - now));
        if (rc < 0) {
            if (errno == EINTR) continue;
            failure = -errno;
            break;
        }
        if (polls[0].revents & POLLIN) {
            int fd = accept(polls[0].fd, NULL, NULL);
            if (fd >= 0) {
                rc = hid_nonblock(fd);
                if (!rc) rc = hid_check_peer(fd, peer);
                if (!rc) {
                    if (pending >= 0) close(pending);
                    return fd;
                }
                close(fd);
                failure = rc;
            }
        }
        if (polls[0].revents & (POLLHUP | POLLERR | POLLNVAL)) {
            failure = -EIO;
            break;
        }
        if (pending >= 0 && polls[1].revents) {
            int err = 0;
            socklen_t len = sizeof(err);
            if (getsockopt(pending, SOL_SOCKET, SO_ERROR, &err, &len)) err = errno;
            failure = err ? -err : hid_check_peer(pending, peer);
            if (!failure) return pending;
            close(pending);
            pending = -1;
        }
    }
    if (pending >= 0) close(pending);
    return failure;
}

static int hid_send(int fd, const uint8_t *packet, size_t size)
{
    ssize_t sent = send(fd, packet, size, MSG_NOSIGNAL);
    return sent == (ssize_t)size ? 0 : (sent < 0 ? -errno : -EIO);
}

// Linux v6.6 hid-playstation.c dualsense_output_report_common. The first
// byte of the wire packet is HIDP DATA/OUTPUT. Include it in the CRC.
enum hid_action { HID_FULL, HID_FADE, HID_CYAN, HID_PULSE, HID_STOP };
static void hid_build(enum hid_action action, unsigned seq, uint8_t frame[BT_SIZE+1])
{
    frame[0] = 0xa2;
    uint8_t *p = frame + 1;
    if (action == HID_PULSE || action == HID_STOP) {
        uint8_t level = action == HID_PULSE ? 28 : 0;
        rumble_packet(DUALSENSE, true, seq, level, level, p);
        return;
    }
    enhance(DUALSENSE, p);
    p[1] = (uint8_t)((seq & 15) << 4);
    uint8_t *common = p + 3;
    if (action == HID_FADE) {
        common[38] = 2;
        common[41] = 2;
    } else if (action == HID_CYAN) {
        common[1] = 4;
        common[45] = 200;
        common[46] = 255;
    }
    uint32_t crc = (uint32_t)crc32(0, frame, BT_SIZE+1-4);
    memcpy(p+BT_SIZE-4, &crc, 4);
}

static int hid_write_output(int fd, unsigned *seq, enum hid_action action)
{
    uint8_t frame[BT_SIZE+1];
    hid_build(action, (*seq)++, frame);
    return hid_send(fd, frame, sizeof(frame));
}

struct hid_data {
    unsigned battery_code, power_state, held;
    struct attitude pose;
    struct pointer pointer;
    unsigned simple, valid, invalid, moving, contacts, touch_moves;
    unsigned buttons, rising, hat, sticks, triggers, fresh, peak_gyro, peak_accel;
    int64_t first, last, max_gap;
};

static bool hid_parse(struct hid_data *s, const uint8_t *data, size_t n, int64_t now)
{
    struct gamepad g;
    struct sample touch;
    // Compact reports contain no sample clock, touch or gyro. Count their
    // wire envelope only, never use them to authorize controller effects.
    if (n == 11 && data[0] == 0xa1 && data[1] == 0x01) {
        ++s->simple;
        return false;
    }
    uint32_t prior = s->pose.ticks;
    if (n != BT_SIZE+1 || data[0] != 0xa1 ||
        !read_gamepad(DUALSENSE, true, data+1, n-1, &s->pose, &g) ||
        !decode(DUALSENSE, true, data+1, n-1, &touch)) {
        ++s->invalid;
        return false;
    }
    if (!s->valid) s->first = now;
    else {
        if (now - s->last > s->max_gap) s->max_gap = now - s->last;
        if (s->pose.ticks != prior) ++s->fresh;
        s->rising |= g.buttons & ~s->buttons;
    }
    s->last = now;
    ++s->valid;
    s->buttons = g.buttons;
    s->held |= g.buttons;
    // Common report starts after HIDP, report ID and Bluetooth prefix.
    s->battery_code = data[3+52] & 15;
    s->power_state = data[3+52] >> 4;
    unsigned speed = 0;
    for (int i=0; i<3; ++i) {
        unsigned rate = (unsigned)abs(g.gyro[i]);
        unsigned accel = (unsigned)abs(g.accel[i]);
        if (rate > speed) speed = rate;
        if (accel > s->peak_accel) s->peak_accel = accel;
    }
    if (speed > s->peak_gyro) s->peak_gyro = speed;
    if (speed > 128) ++s->moving;
    s->hat |= g.axis[HAT_X] != 0 || g.axis[HAT_Y] != 0;
    for (int i=0; i<4; ++i) if (abs(g.axis[i]) > 24) s->sticks |= 1u << (i/2);
    if (g.axis[TRIGGER_L] > 24) s->triggers |= 1;
    if (g.axis[TRIGGER_R] > 24) s->triggers |= 2;
    struct change move = track(&s->pointer, &touch);
    if (touch.count) ++s->contacts;
    if (move.dx || move.dy || move.wheel) ++s->touch_moves;
    return true;
}

static int hid_calibration(const uint8_t *data, size_t n)
{
    if (n != 42 || data[0] != 0xa3 || data[1] != 0x05) return 0;
    uint32_t crc;
    memcpy(&crc, data+38, 4);
    return crc == (uint32_t)crc32(0, data, 38);
}

// No uinput, HIDP kernel registration or persistent writes. A successful
// output send measures only local enqueue. Verify LED and rumble in person.
static void hid_stream(int ctl, int intr)
{
    const uint8_t get_calib[] = {0x43, 0x05};
    unsigned seq = 0;
    int get_rc = hid_send(ctl, get_calib, sizeof(get_calib));
    int setup = hid_write_output(intr, &seq, HID_FULL);
    int cause = 0, feature_ok = 0, fade = -1, cyan = -1, pulse = -1, stopped = -1;
    int64_t began = bt_now(), fade_at = 0, stop_at = 0;
    const int64_t deadline = began + HID_DURATION_MS;
    bool effects_attempted = false;
    struct hid_data s = {0};
    while (bt_now() < deadline) {
        int64_t now = bt_now();
        if (now >= deadline) break;
        if (stop_at && now >= stop_at) {
            stopped = hid_write_output(intr, &seq, HID_STOP);
            if (!stopped) stop_at = 0;
        }
        // Only a live, CRC-checked DualSense stream may receive effects.
        if (!fade_at && now - began >= 3000 && s.valid >= 3 && s.fresh >= 2 && now - s.last <= 35) {
            fade = hid_write_output(intr, &seq, HID_FADE);
            fade_at = now;
        }
        if (fade_at && !effects_attempted && now - fade_at >= 80 &&
            now - s.last <= 35 && deadline - now > 450) {
            effects_attempted = true;
            cyan = hid_write_output(intr, &seq, HID_CYAN);
            pulse = hid_write_output(intr, &seq, HID_PULSE);
            if (!pulse) stop_at = now + 120;
        }
        int64_t wait = deadline - now;
        if (wait > 20) wait = 20;
        if (stop_at > now && wait > stop_at - now) wait = stop_at - now;
        struct pollfd polls[2] = {{ctl, POLLIN, 0}, {intr, POLLIN, 0}};
        int rc = poll(polls, 2, (int)wait);
        if (rc < 0 && errno == EINTR) continue;
        if (rc < 0) { cause = -errno; break; }
        uint8_t pkt[128];
        for (int i=0; i<2; ++i) {
            if (polls[i].revents & POLLIN) {
                ssize_t n = recv(polls[i].fd, pkt, sizeof(pkt), 0);
                if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
                if (n <= 0) { cause = n < 0 ? -errno : -ECONNRESET; break; }
                if (i) hid_parse(&s, pkt, (size_t)n, bt_now());
                else if (pkt[0] == 0x15) { cause = -ENOLINK; break; }
                else if (hid_calibration(pkt, (size_t)n)) feature_ok = 1;
            }
            if (polls[i].revents & (POLLERR|POLLHUP|POLLNVAL)) {
                cause = -ENOTCONN;
                break;
            }
        }
        if (cause) break;
    }
    if (stop_at) stopped = hid_write_output(intr, &seq, HID_STOP);
    report("HID duration_ms=%lld link_rc=%d compact=%u full=%u invalid=%u fresh=%u active_ms=%lld max_gap_ms=%lld",
           (long long)(bt_now()-began), cause, s.simple, s.valid, s.invalid, s.fresh,
           (long long)(s.last-s.first), (long long)s.max_gap);
    if (s.valid)
        report("HID battery_step=%u power_state=%u held_or_pressed=%04x",
               s.battery_code, s.power_state, s.held);
    report("HID gyro_peak=%u accel_peak=%u moving=%u contact=%u touch_motion=%u sticks=%u triggers=%u hat=%u Cross=%u PS=%u button_edges=%04x",
           s.peak_gyro, s.peak_accel, s.moving, s.contacts, s.touch_moves, s.sticks, s.triggers,
           s.hat, (s.rising>>CROSS)&1, (s.rising>>PS)&1, s.rising);
    report("HID get_rc=%d calib_crc_ok=%d tx_rc full=%d fade=%d cyan=%d pulse=%d stop=%d",
           get_rc, feature_ok, setup, fade, cyan, pulse, stopped);
}

static void probe_hid(const uint8_t peer[6])
{
    int64_t t = bt_now();
    if (hid_listeners[0] < 0 || hid_listeners[1] < 0) {
        report("HID listeners unavailable");
        return;
    }
    int ctl = hid_channel(peer, 0, t + 1800);
    if (ctl < 0) { report("HID control failed rc=%d", ctl); return; }
    int intr = hid_channel(peer, 1, t + 3500);
    if (intr < 0) report("HID interrupt failed rc=%d", intr);
    else {
        report("HID encrypted channels established ms=%lld", (long long)(bt_now()-t));
        hid_stream(ctl, intr);
        close(intr);
    }
    close(ctl);
}
