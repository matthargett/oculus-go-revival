// SPDX-License-Identifier: GPL-2.0-only
// Included by probe-bt.h. Pinned Linux 4.4 management wire protocol from
// include/net/bluetooth/mgmt.h and drivers/bluetooth/hci_uart.h.
#pragma once
#include <sys/socket.h>
#if defined(PACIFIC_HID) && PACIFIC_HID
#include "probe-hid.h"
#include "probe-sdp.h"
#endif

enum {
    GO_BT_FAMILY=31, GO_BT_PROTO_HCI=1, GO_HCI_CONTROL=3,
    GO_HCI_LDISC=15, GO_HCI_H4=0,
    GO_MC_READ_INFO=4, GO_MC_POWER=5, GO_MC_SSP=11, GO_MC_IO_CAP=0x18,
    GO_MC_PAIR=0x19, GO_MC_CANCEL=0x1a, GO_MC_CONFIRM=0x1c,
    GO_MC_START=0x23, GO_MC_STOP=0x24,
    GO_ME_COMPLETE=1, GO_ME_STATUS=2, GO_ME_ERROR=3, GO_ME_ADDED=4,
    GO_ME_REMOVED=5, GO_ME_KEY=9, GO_ME_LINK=11, GO_ME_DOWN=12,
    GO_ME_FAILED=13, GO_ME_CONFIRM=15, GO_ME_AUTH_FAIL=17,
    GO_ME_FOUND=18, GO_ME_DISCOVERING=19,
    GO_MS_POWERED=1, GO_MS_BONDABLE=16, GO_MS_SSP=64, GO_MS_CLASSIC=128
};
struct bt_mgmt {
    int fd, index;
    const uint8_t *peer;
    unsigned settings;
    int seen, incompatible, scanning, key;
    unsigned reports, pads, reverse;
};

static int bt_valid_address(const uint8_t *addr)
{
    const uint8_t zero[6]={0}, full[6]={255,255,255,255,255,255};
    return addr && memcmp(addr,zero,6) && memcmp(addr,full,6);
}

static int bt_mgmt_open(void)
{
    int fd=socket(GO_BT_FAMILY, SOCK_RAW|SOCK_NONBLOCK|SOCK_CLOEXEC, GO_BT_PROTO_HCI);
    if (fd<0) return -errno;
    struct { uint16_t family, dev, channel; } addr={GO_BT_FAMILY,0xffff,GO_HCI_CONTROL};
    if (bind(fd,(const struct sockaddr *)&addr,sizeof addr)<0) {
        int rc=-errno;
        close(fd);
        return rc;
    }
    return fd;
}

static int bt_mgmt_send(struct bt_mgmt *m, unsigned op, const void *data, uint8_t len)
{
    uint8_t frame[14]={(uint8_t)op,(uint8_t)(op>>8),(uint8_t)m->index,
                       (uint8_t)(m->index>>8),len,0};
    if (len>sizeof frame-6) return -EINVAL;
    if (len) memcpy(frame+6,data,len);
    ssize_t n=send(m->fd,frame,6+len,0);
    return n<0 ? -errno : n!=6+len ? -EIO : 0;
}

// Address is a previously identified DualSense supplied out-of-band to the
// one-shot image. Devices may omit the optional Device ID EIR. Reject a
// conflicting USB vendor/product, malformed fields, or a non-Classic result.
static int bt_mgmt_candidate(const uint8_t *p, unsigned n)
{
    if (n<14 || p[6] || (bt_le32(p+8)&4) || bt_le16(p+12)!=n-14) return 0;
    for (unsigned pos=14; pos<n;) {
        unsigned len=p[pos++];
        if (!len) break;
        if (len>n-pos) return 0;
        if (p[pos]==0x10) {
            if (len!=9 || bt_le16(p+pos+1)!=2 || bt_le16(p+pos+3)!=0x054c)
                return 0;
            unsigned pid=bt_le16(p+pos+5);
            if (pid!=0x0ce6 && pid!=0x0df2) return 0;
        }
        pos+=len;
    }
    return 1;
}

// Diagnostic counts only. Never select a different device on the basis of
// a gamepad class, controller name or reversed address.
static void bt_mgmt_count(struct bt_mgmt *m, const uint8_t *p, unsigned n)
{
    if (!m->peer || n<14 || p[6] || bt_le16(p+12)!=n-14) return;
    m->reports++;
    unsigned diff=0;
    for (unsigned i=0; i<6; i++) diff|=p[i]^m->peer[5-i];
    if (!diff) m->reverse++;
    for (unsigned pos=14; pos<n;) {
        unsigned len=p[pos++];
        if (!len || len>n-pos) break;
        if (p[pos]==0x0d && len==4 && (p[pos+2]&31)==5 &&
            ((p[pos+1]&60)==8 || (p[pos+1]&60)==4)) {
            m->pads++;
            break;
        }
        pos+=len;
    }
}

// Positive means the requested event or command completed. Non-target
// devices never receive a command. Event payloads never go into the log.
static int bt_mgmt_event(struct bt_mgmt *m, unsigned ev, const uint8_t *p,
                         unsigned n, unsigned expect)
{
    int target=m->peer && n>=7 && p[6]==0 && !memcmp(p,m->peer,6);
    if (ev==GO_ME_ADDED && !expect) return 1;
    if (ev==GO_ME_ERROR || ev==GO_ME_REMOVED) return -EIO;
    if (ev==GO_ME_COMPLETE || ev==GO_ME_STATUS) {
        if (n<3) return -EPROTO;
        unsigned op=bt_le16(p);
        if (op==GO_MC_CONFIRM && p[2]) return -EACCES;
        if (op!=expect) return 0;
        if (p[2]) {
            report("bt management op=%02x status=%02x",op,p[2]);
            return -EIO;
        }
        if (ev==GO_ME_STATUS) return 0;
        if (op==GO_MC_READ_INFO) {
            if (n<20 || !bt_valid_address(p+3)) return -EADDRNOTAVAIL;
            m->settings=bt_le32(p+16);
        }
        if (op==GO_MC_PAIR && (!m->peer || n!=10 || p[9] || memcmp(p+3,m->peer,6)))
            return -EPROTO;
        return 1;
    }
    if (ev==GO_ME_DISCOVERING && n==2 && p[0]==1) m->scanning=!!p[1];
    if (ev==GO_ME_FOUND && m->scanning) bt_mgmt_count(m,p,n);
    if (ev==GO_ME_FOUND && target && m->scanning) {
        if (bt_mgmt_candidate(p,n)) m->seen=1;
        else m->incompatible=1;
    }
    if (expect!=GO_MC_PAIR || !m->peer) return 0;
    if (ev==GO_ME_KEY && n>=8 && !p[7] && !memcmp(p+1,m->peer,6))
        m->key=1; // Only retain that an event arrived.
    if (target && ev==GO_ME_LINK) report("bt pinned ACL connected");
    if (target && ev==GO_ME_CONFIRM && n==12) {
        // Never auto-confirm a numeric comparison. NoInputNoOutput Just
        // Works is ordinarily accepted directly by hci_event.c.
        if (p[7]!=1) return -EACCES;
        return bt_mgmt_send(m,GO_MC_CONFIRM,p,7);
    }
    if (target && (ev==GO_ME_FAILED || ev==GO_ME_AUTH_FAIL || ev==GO_ME_DOWN)) {
        report("bt pinned link event=%02x reason=%02x",ev,n>=8 ? p[7] : 0);
        return -ECONNABORTED;
    }
    return 0;
}

static int bt_mgmt_next(struct bt_mgmt *m,unsigned expect,int64_t until)
{
    int64_t left=until-bt_now();
    if (left<=0) return -ETIMEDOUT;
    struct pollfd pfd={m->fd,POLLIN,0};
    int rc=poll(&pfd,1,(int)left);
    if (rc<0) return errno==EINTR ? 0 : -errno;
    if (!rc) return -ETIMEDOUT;
    uint8_t v[1024];
    ssize_t got=recv(m->fd,v,sizeof v,0);
    if (got<0) return errno==EAGAIN || errno==EINTR ? 0 : -errno;
    if (got<6 || bt_le16(v+4)!=(unsigned)got-6) return -EPROTO;
    if (bt_le16(v+2)!=(unsigned)m->index) return 0;
    rc=bt_mgmt_event(m,bt_le16(v),v+6,(unsigned)got-6,expect);
    // The MGMT socket also receives key notifications. Discard all data.
    volatile uint8_t *erase=v;
    while (got-->0) *erase++=0;
    return rc;
}

static int bt_mgmt_wait(struct bt_mgmt *m, unsigned op, int ms)
{
    int64_t until=bt_now()+ms;
    int rc;
    do rc=bt_mgmt_next(m,op,until); while (!rc);
    if (rc<0) report("bt management op=%02x rc=%d",op,rc);
    return rc<0 ? rc : 0;
}

static int bt_mgmt_issue(struct bt_mgmt *m,unsigned op,int value)
{
    uint8_t arg=(uint8_t)value;
    int rc=bt_mgmt_send(m,op,&arg,value<0 ? 0 : 1);
    return rc<0 ? rc : bt_mgmt_wait(m,op,2500);
}

static int bt_mgmt_discover(struct bt_mgmt *m)
{
    int64_t until=bt_now()+50000;
    int runs=0;
    while (bt_now()<until && runs<6 && !m->seen && !m->incompatible) {
        runs++;
        m->scanning=1;
        int rc=bt_mgmt_issue(m,GO_MC_START,1); // BR/EDR only
        if (rc<0) return rc;
        while (m->scanning && !m->seen && !m->incompatible) {
            rc=bt_mgmt_next(m,GO_MC_START,until);
            if (rc<0) break;
        }
        if (m->scanning) {
            int stopped=bt_mgmt_issue(m,GO_MC_STOP,1);
            m->scanning=0;
            if (stopped<0) return stopped;
        }
        if (rc<0 && rc!=-ETIMEDOUT) return rc;
    }
    report("bt Classic scans=%d reports=%u gamepad=%u reversed=%u pinned=%d mismatch=%d",
           runs,m->reports,m->pads,m->reverse,m->seen,m->incompatible);
    return m->seen && !m->incompatible ? 0 : -ENODEV;
}

#if defined(PACIFIC_BT_WATCH) && PACIFIC_BT_WATCH
#include "probe-bt-watch.h"
#endif

static int bt_mgmt_pair(struct bt_mgmt *m)
{
    int rc=bt_mgmt_discover(m);
    if (rc<0) return rc;
#if defined(PACIFIC_HID) && PACIFIC_HID
    rc=probe_hid_listen();
    if (rc<0) { probe_hid_close(); return rc; }
    rc=sdp_begin(m->peer);
    if (rc<0) {
        report("SDP listener rc=%d",rc);
        probe_hid_close();
        return rc;
    }
#endif
#if defined(PACIFIC_BT_WATCH) && PACIFIC_BT_WATCH
    int watch=bt_watch_open(m->index);
#endif
    uint8_t pair[8]={0};
    memcpy(pair,m->peer,6);
    pair[7]=3; // NoInputNoOutput, outgoing only, no global bondable flag.
    rc=bt_mgmt_send(m,GO_MC_PAIR,pair,sizeof pair);
    if (!rc) {
        rc=bt_mgmt_wait(m,GO_MC_PAIR,12000);
        if (rc==-ETIMEDOUT) bt_mgmt_send(m,GO_MC_CANCEL,pair,7);
    }
    report("bt pinned SSP rc=%d new-key-event=%d",rc,m->key);
#if defined(PACIFIC_HID) && PACIFIC_HID
    if (!rc) probe_hid(m->peer);
    sdp_end();
    probe_hid_close();
#endif
#if defined(PACIFIC_BT_WATCH) && PACIFIC_BT_WATCH
    bt_watch_finish(watch,m->peer);
#endif
    return rc;
}

// Bind before switching line discipline to observe this exact adapter's
// asynchronous startup. Never operate on a pre-existing HCI adapter.
static int bt_linux_handoff(int uart, const uint8_t *peer)
{
    if (peer && !bt_valid_address(peer)) return -EINVAL;
    struct bt_mgmt m={.fd=bt_mgmt_open(),.index=-1,.peer=peer};
    if (m.fd<0) { report("bt management socket rc=%d",m.fd); return m.fd; }
    int hci=GO_HCI_LDISC, normal=0, attached=0, powered=0;
    int rc=0;
    if (ioctl(uart,TIOCSETD,&hci)<0) { rc=-errno; goto done; }
    attached=1;
    if (ioctl(uart,_IOW('U',200,int),GO_HCI_H4)<0 ||
        (m.index=ioctl(uart,_IOR('U',202,int),0))<0) { rc=-errno; goto done; }
    report("bt UART attached H4 index=%d",m.index);
    rc=bt_mgmt_wait(&m,0,4500);
    if (rc<0) goto done;
    rc=bt_mgmt_issue(&m,GO_MC_READ_INFO,-1);
    if (rc<0) goto done;
    report("bt management settings=%x",m.settings);
    if (!(m.settings&GO_MS_CLASSIC)) { rc=-ENOTSUP; goto done; }
    if (!(m.settings&GO_MS_SSP)) {
        rc=bt_mgmt_issue(&m,GO_MC_SSP,1);
        if (rc<0) goto done;
    }
    rc=bt_mgmt_issue(&m,GO_MC_POWER,1);
    if (rc<0) goto done;
    powered=1;
    rc=bt_mgmt_issue(&m,GO_MC_READ_INFO,-1);
    if (rc<0) goto done;
    report("bt Linux HCI powered settings=%x",m.settings);
    if ((m.settings&(GO_MS_POWERED|GO_MS_SSP|GO_MS_CLASSIC)) !=
        (GO_MS_POWERED|GO_MS_SSP|GO_MS_CLASSIC)) { rc=-EPROTO; goto done; }
    if (peer) {
        if (m.settings&GO_MS_BONDABLE) { rc=-EPERM; goto done; }
        rc=bt_mgmt_issue(&m,GO_MC_IO_CAP,3);
        if (!rc) rc=bt_mgmt_pair(&m);
    }
done:
    if (powered) {
        int off=bt_mgmt_issue(&m,GO_MC_POWER,0);
        report("bt Linux HCI power-down rc=%d",off);
        if (!rc) rc=off;
    }
    if (attached) {
        int detach=ioctl(uart,TIOCSETD,&normal)<0 ? -errno : 0;
        report("bt Linux H4 detach rc=%d",detach);
        if (!rc) rc=detach;
    }
    close(m.fd);
    return rc;
}
