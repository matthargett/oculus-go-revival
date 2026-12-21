// SPDX-License-Identifier: GPL-2.0-only
// Single-use offline 4.4 test. Neither associate nor pair. No peer IDs in logs.
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <linux/genetlink.h>
#include <linux/nl80211.h>
#include <net/if.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
static int out;
static void report(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    char row[512];
    vsnprintf(row, sizeof row, fmt, a);
    va_end(a);
    dprintf(out, "<4>pacific-scan: %s\n", row);
}
#define PACIFIC_BT_FAST 1
#define PACIFIC_BT_LOCAL 1
#define PACIFIC_BT_SCAN 1
#include "../probe-bt.h"
#include "reports.h"

static int bt_discover(struct bt_link *link)
{
    const unsigned char mask[] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x3f};
    const unsigned char lem[] = {0x1f, 0, 0, 0, 0, 0, 0, 0};
    const unsigned char passive[] = {0, 0x40, 0, 0x40, 0, 0, 0};
    const unsigned char enable[] = {1, 1}, disable[] = {0, 0};
    int rc = bt_command(link, 0x0c01, mask, sizeof mask, NULL, 0);
    if (!rc)
        rc = bt_command(link, 0x2001, lem, sizeof lem, NULL, 0);
    if (!rc)
        rc = bt_command(link, 0x200b, passive, sizeof passive, NULL, 0);
    if (!rc)
        rc = bt_command(link, 0x200c, enable, sizeof enable, NULL, 0);
    if (rc) {
        report("LE start rc=%d", rc);
        return rc;
    }
    struct advertisers seen = {0};
    unsigned char buf[260];
    int64_t end = bt_now() + 8000;
    while (bt_now() < end) {
        rc = bt_exact(link->fd, buf, 1, 0, end);
        if (rc == -ETIMEDOUT) {
            rc = 0;
            break;
        }
        if (rc)
            break;
        if (buf[0] != 4) {
            rc = -EPROTO;
            break;
        }
        if ((rc = bt_exact(link->fd, buf, 2, 0, end + 200)))
            break;
        int ev = buf[0], len = buf[1];
        if ((rc = bt_exact(link->fd, buf, len, 0, end + 200)))
            break;
        if (ev == 0x10) {
            rc = -EIO;
            break;
        }
        if (ev != 0x3e || (len && buf[0] != 2))
            continue;
        if (advertising_event(&seen, buf, len)) {
            rc = -EPROTO;
            break;
        }
    }
    int stop = bt_command(link, 0x200c, disable, 2, NULL, 0);
    report("BLE reports=%u distinct=%u rc=%d stop=%d", seen.count, seen.distinct, rc, stop);
    if (rc || stop)
        return rc ? rc : stop;
    return seen.distinct ? 0 : -ENODATA;
}

static int family;
static struct target target;
struct counts {
    unsigned total, matched, fresh, visible, exact, folded, contains, on24, on5;
};
static struct counts stats;
static int64_t trigger;

// Every nested attribute is validated before reading the payload.
static int valid(const struct nlattr *a, size_t remaining)
{
    return remaining >= NLA_HDRLEN && a->nla_len >= NLA_HDRLEN &&
           NLA_ALIGN(a->nla_len) <= remaining;
}

static int bss(const struct nlattr *b)
{
    uint32_t age = UINT32_MAX, mhz = 0;
    struct observation hit = {0};
    size_t n = b->nla_len - NLA_HDRLEN;
    const struct nlattr *a = b + 1;
    while (n) {
        if (!valid(a, n))
            return -EPROTO;
        const unsigned char *p = (const void *)(a + 1);
        unsigned len = a->nla_len - NLA_HDRLEN;
        switch (a->nla_type & NLA_TYPE_MASK) {
        case NL80211_BSS_SEEN_MS_AGO:
            if (len != 4)
                return -EPROTO;
            memcpy(&age, p, 4);
            break;
        case NL80211_BSS_FREQUENCY:
            if (len != 4)
                return -EPROTO;
            memcpy(&mhz, p, 4);
            break;
        case NL80211_BSS_INFORMATION_ELEMENTS:
        case NL80211_BSS_BEACON_IES:
            inspect_ies(&hit, &target, p, len);
            break;
        }
        size_t span = NLA_ALIGN(a->nla_len);
        n -= span;
        a = (const void *)((const uint8_t *)a + span);
    }
    stats.total++;
    stats.matched += hit.exact;
    // Kernel scan ages are jiffy-quantized. Never count a stale BSS
    // merely because an earlier scan returned it.
    if (age <= bt_now() - trigger + 30) {
        stats.fresh++;
        stats.visible += hit.visible;
        stats.exact += hit.exact;
        stats.folded += hit.folded;
        stats.contains += hit.contains;
        stats.on24 += mhz >= 2400 && mhz < 2500;
        stats.on5 += mhz >= 4900 && mhz < 6000;
    }
    return 0;
}

static int reply(const struct nlmsghdr *h, int id)
{
    size_t header = NLMSG_HDRLEN + GENL_HDRLEN;
    if (h->nlmsg_len < header)
        return -EPROTO;
    const struct nlattr *a = (const void *)((const uint8_t *)h + header);
    size_t n = h->nlmsg_len - header;
    while (n) {
        if (!valid(a, n))
            return -EPROTO;
        int type = a->nla_type & NLA_TYPE_MASK;
        if (id == GENL_ID_CTRL && type == CTRL_ATTR_FAMILY_ID) {
            if (a->nla_len != NLA_HDRLEN + 2)
                return -EPROTO;
            family = bt_le16((const uint8_t *)(a + 1));
        }
        if (id != GENL_ID_CTRL && type == NL80211_ATTR_BSS) {
            int rc = bss(a);
            if (rc)
                return rc;
        }
        size_t span = NLA_ALIGN(a->nla_len);
        n -= span;
        a = (const void *)((const uint8_t *)a + span);
    }
    return 0;
}

static int request(int fd, int cmd, unsigned index)
{
    static unsigned seq;
    unsigned char data[65536] __attribute__((aligned(8))) = {0};
    struct nlmsghdr *h = (void *)data;
    struct genlmsghdr *g = (void *)(h + 1);
    struct nlattr *a = (void *)(g + 1);
    int id = index ? family : GENL_ID_CTRL;
    h->nlmsg_seq = ++seq;
    h->nlmsg_type = id;
    h->nlmsg_flags =
        NLM_F_REQUEST | ((index && cmd == NL80211_CMD_GET_SCAN) ? NLM_F_DUMP : NLM_F_ACK);
    h->nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN);
    g->cmd = cmd;
    g->version = 1;
    if (!index) {
        a->nla_type = CTRL_ATTR_FAMILY_NAME;
        a->nla_len = NLA_HDRLEN + sizeof "nl80211";
        memcpy(a + 1, "nl80211", sizeof "nl80211");
    } else {
        a->nla_type = NL80211_ATTR_IFINDEX;
        a->nla_len = NLA_HDRLEN + sizeof index;
        memcpy(a + 1, &index, sizeof index);
    }
    h->nlmsg_len += NLA_ALIGN(a->nla_len);
    struct sockaddr_nl dst = {.nl_family = AF_NETLINK};
    if (sendto(fd, h, h->nlmsg_len, 0, (void *)&dst, sizeof dst) < 0)
        return -errno;
    for (int i = 0; i < 512; i++) {
        socklen_t fromlen = sizeof dst;
        int n = recvfrom(fd, data, sizeof data, MSG_TRUNC, (void *)&dst, &fromlen);
        if (n < 0)
            return -errno;
        if (!n || n > sizeof data || fromlen != sizeof dst || dst.nl_pid)
            return -EPROTO;
        for (h = (void *)data; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
            if (h->nlmsg_seq != seq)
                continue;
            if (h->nlmsg_flags & NLM_F_DUMP_INTR)
                return -EINTR;
            if (h->nlmsg_type == NLMSG_DONE || h->nlmsg_type == NLMSG_ERROR) {
                int status;
                if (h->nlmsg_type == NLMSG_DONE && h->nlmsg_len == NLMSG_HDRLEN)
                    return 0;
                if (h->nlmsg_len < NLMSG_LENGTH(sizeof status))
                    return -EPROTO;
                memcpy(&status, NLMSG_DATA(h), sizeof status);
                return status;
            }
            if (h->nlmsg_type != id)
                continue;
            int rc = reply(h, id);
            if (rc)
                return rc;
        }
        if (n)
            return -EPROTO;
    }
    return -EOVERFLOW;
}

static int surveys(unsigned index)
{
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
    if (fd < 0)
        return -errno;
    struct timeval wait = {.tv_sec = 3};
    int rc = 0;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait)))
        rc = -errno;
    if (!rc)
        rc = request(fd, CTRL_CMD_GETFAMILY, 0);
    if (!rc && !family)
        rc = -ENOENT;
    report("nl80211=%d rc=%d", family, rc);
    if (rc) {
        close(fd);
        return rc;
    }
    for (int i = 0; i < 2; i++) {
        // Omitting NL80211_ATTR_SCAN_SSIDS requests passive scanning.
        trigger = bt_now();
        rc = request(fd, NL80211_CMD_TRIGGER_SCAN, index);
        report("passive trigger rc=%d", rc);
        if (rc && rc != -EBUSY)
            break;
        sleep(7);
        if (rc)
            continue;
        memset(&stats, 0, sizeof stats);
        rc = request(fd, NL80211_CMD_GET_SCAN, index);
        report("WLAN dump rc=%d BSS=%u target=%u fresh=%u targetFresh=%u folded=%u contains=%u "
               "visible=%u band24=%u band5=%u",
               rc, stats.total, stats.matched, stats.fresh, stats.exact, stats.folded,
               stats.contains, stats.visible, stats.on24, stats.on5);
        if (!rc && stats.exact)
            break;
        if (!rc)
            rc = -ENODATA;
    }
    close(fd);
    return rc;
}

static int scan(void)
{
    int fd = open("/radio.ko", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return -errno;
    int rc = syscall(__NR_finit_module, fd, "", 0) ? -errno : 0;
    close(fd);
    report("signed module rc=%d", rc);
    if (rc)
        return rc;
    unsigned index = 0;
    for (int i = 0; i < 50 && !index; i++) {
        index = if_nametoindex("wlan0");
        if (!index)
            usleep(100000);
    }
    if (!index)
        return -ENODEV;
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -errno;
    struct ifreq ifr = {.ifr_name = "wlan0"};
    if (ioctl(fd, SIOCGIFFLAGS, &ifr))
        rc = -errno;
    else if (ifr.ifr_flags & IFF_UP)
        rc = -EBUSY;
    else {
        short saved = ifr.ifr_flags;
        ifr.ifr_flags |= IFF_UP;
        if (ioctl(fd, SIOCSIFFLAGS, &ifr))
            rc = -errno;
        else {
            rc = surveys(index);
            ifr.ifr_flags = saved;
            if (ioctl(fd, SIOCSIFFLAGS, &ifr)) {
                int err = -errno;
                report("interface restore rc=%d", err);
                rc = err;
            }
        }
    }
    close(fd);
    return rc;
}

int main(void)
{
    struct utsname u;
    if (getuid() != 0)
        return 11;
    if (uname(&u))
        return 12;
    if (strcmp(u.release, "4.4.302-pacific"))
        return 13;
    if (!access("/dev/block/bootdevice", F_OK) || errno != ENOENT)
        return 14;
    out = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (out < 0)
        return 30 + errno;
    alarm(48);
    report("Pacific radio scan start");
    int len = bt_file("/scan-ssid", target.bytes, sizeof target.bytes);
    if (len < 1 || len > 32 || !memcmp(target.bytes, (uint8_t[32]){0}, len))
        return 4;
    target.size = len;
    int bt = bt_probe_controller(NULL);
    int wifi = scan();
    report("WLAN end rc=%d bt=%d", wifi, bt);
    return (bt ? 1 : 0) | (wifi ? 2 : 0);
}
