// SPDX-License-Identifier: GPL-2.0-only
// Included by probe-bt-mgmt.h, for a single pinned BR/EDR diagnostic only.
// Receive HCI events on the newly created adapter. No ACL, keys, commands,
// vendor events, or payload dumps. No changes to radio/link policy.
#pragma once

enum {
    GO_WH_PACKET=4, GO_WH_CONNECT=3, GO_WH_DISCONNECT=5, GO_WH_AUTH=6,
    GO_WH_CIPHER=8, GO_WH_CMD_STATUS=15, GO_WH_MODE=20, GO_WH_PEER_CAP=50,
    GO_WH_DISCONNECT_OP=0x0406
};

static int bt_watch_open(unsigned index)
{
    int fd=socket(GO_BT_FAMILY,SOCK_RAW|SOCK_NONBLOCK|SOCK_CLOEXEC,GO_BT_PROTO_HCI);
    if (fd<0) return -errno;
    // Linux 4.4 include/net/bluetooth/hci_sock.h: struct hci_ufilter.
    // The opcode field applies only to command complete/status events.
    const struct {
        uint32_t type, events[2];
        uint16_t opcode, pad;
    } filter={1u<<GO_WH_PACKET,
              {(1u<<GO_WH_CONNECT)|(1u<<GO_WH_DISCONNECT)|(1u<<GO_WH_AUTH)|
               (1u<<GO_WH_CIPHER)|(1u<<GO_WH_CMD_STATUS)|(1u<<GO_WH_MODE),
               (1u<<(GO_WH_PEER_CAP-32))},GO_WH_DISCONNECT_OP,0};
    const struct { uint16_t family, dev, channel; } addr={GO_BT_FAMILY,index,0};
    if (setsockopt(fd,0,2,&filter,sizeof filter)<0 || // SOL_HCI, HCI_FILTER
        bind(fd,(const struct sockaddr *)&addr,sizeof addr)<0) {
        int rc=-errno;
        close(fd);
        return rc;
    }
    return fd;
}

struct bt_watch {
    int handle, auth, cipher, mode, interval, peer_auth;
    int cmd_status, down, reason;
};

static void bt_watch_event(struct bt_watch *w, const uint8_t peer[6],
                           const uint8_t *e, unsigned n)
{
    if (n<3 || e[0]!=GO_WH_PACKET || n!=3u+e[2]) return;
    unsigned len=e[2];
    const uint8_t *p=e+3;
    if (e[1]==GO_WH_CONNECT && len==11 && !p[0] && p[9]==1 && !memcmp(peer,p+3,6)) {
        w->handle=(int)bt_le16(p+1);
        w->mode=0; // New BR/EDR links start in active mode.
        w->cipher=p[10];
        return;
    }
    if (e[1]==GO_WH_PEER_CAP && len==9 && !memcmp(peer,p,6)) {
        w->peer_auth=p[8];
        return;
    }
    if (w->handle<0 || w->down==0) return;
    // Command Status has no handle. The one-shot adapter is nonconnectable,
    // and the initiator has selected only one peer. This is adapter-wide.
    if (e[1]==GO_WH_CMD_STATUS && len==4 && bt_le16(p+2)==GO_WH_DISCONNECT_OP) {
        w->cmd_status=p[0];
        return;
    }
    if (len<3 || bt_le16(p+1)!=(unsigned)w->handle) return;
    if (e[1]==GO_WH_AUTH && len==3) w->auth=p[0];
    if (e[1]==GO_WH_CIPHER && len==4 && !p[0]) w->cipher=p[3];
    if (e[1]==GO_WH_MODE && len==6 && !p[0]) {
        w->mode=p[3];
        w->interval=bt_le16(p+4);
    }
    if (e[1]==GO_WH_DISCONNECT && len==4) {
        w->down=p[0];
        if (!w->down) w->reason=p[3];
    }
}

// Drain once, before requesting host power-down. Allow a short window for
// an ACL disconnect following L2CAP loss, below the kernel's 2s idle timer.
static void bt_watch_finish(int fd, const uint8_t peer[6])
{
    if (fd<0) { report("bt HCI watch open rc=%d",fd); return; }
    struct bt_watch w={-1,-1,-1,-1,-1,-1,-1,-1,-1};
    int64_t end=bt_now()+450;
    int err=0;
    for (unsigned i=0;i<64 && w.down!=0;i++) {
        int64_t left=end-bt_now();
        if (left<=0) break;
        struct pollfd pfd={fd,POLLIN,0};
        int rc=poll(&pfd,1,(int)left);
        if (rc<0 && errno==EINTR) continue;
        if (rc<0) { err=-errno; break; }
        if (!rc) break;
        if (!(pfd.revents&POLLIN)) { err=-EIO; break; }
        uint8_t e[16];
        ssize_t n=recv(fd,e,sizeof e,MSG_DONTWAIT);
        if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
        if (n<=0) { err=n<0 ? -errno : -EIO; break; }
        bt_watch_event(&w,peer,e,(unsigned)n);
    }
    close(fd);
    // Decimal fields, -1 if the applicable event was never seen.
    report("bt HCI watch rc=%d acl=%d peer_auth=%d auth=%d cipher=%d mode=%d interval=%d",
           err,w.handle>=0,w.peer_auth,w.auth,w.cipher,w.mode,w.interval);
    report("bt HCI pre-poweroff disconnect_cmd_status=%d disconnect_status=%d reason=%d",
           w.cmd_status,w.down,w.reason);
}
