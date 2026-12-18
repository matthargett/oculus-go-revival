// SPDX-License-Identifier: GPL-2.0-only
// One temporary Device ID record for the selected peer. Include after probe-hid.h.
#pragma once
#include <pthread.h>
#include <stdatomic.h>

enum { SDP_PDU_CAP = 96 };
static unsigned sdp_u16(const uint8_t *p) { return (p[0]<<8) | p[1]; }
static int sdp_sequence(const uint8_t **p, const uint8_t *end)
{
    if (*p>=end || **p<0x35 || **p>0x37) return -1;
    int bytes = 1 << (**p-0x35);
    ++*p;
    if (end-*p < bytes) return -1;
    unsigned len=0;
    while (bytes--) len=(len<<8) | *(*p)++;
    return len && len<=(unsigned)(end-*p) ? (int)len : -1;
}

// SDP ServiceSearch, ServiceAttribute and ServiceSearchAttribute only.
// One-byte continuation offsets into a fixed, deterministic attribute list.
static int sdp_reply(const uint8_t *p, size_t n, uint8_t out[SDP_PDU_CAP], int *matched)
{
    // Attribute IDs in ascending order, then encoded byte count and data.
    // USB ID source, measured Go VID/PID. No invented product revision.
    static const uint8_t attrs[][13]={
        {0,0,5,0x0a,0,1,0,1},
        {0,1,5,0x35,3,0x19,0x12,0},
        {0,5,5,0x35,3,0x19,0x10,2},
        {0,9,10,0x35,8,0x35,6,0x19,0x12,0,9,1,3},
        {2,0,3,9,1,3}, {2,1,3,9,0x28,0x33}, {2,2,3,9,0,0x86},
        {2,3,3,9,0,0}, {2,4,2,0x28,1}, {2,5,3,9,0,2}
    };
    static const uint8_t suffix[]={0,0,0x10,0,0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb};
    *matched=0;
    if (n<5) return 0;
    const uint8_t *end=p+n;
    int op=p[0], err=3, hit=1;
    out[1]=p[1]; out[2]=p[2]; out[3]=0;
    if (sdp_u16(p+3)!=n-5) { err=4; goto bad; }
    p+=5;
    if (op==4) {
        if (end-p<4) goto bad;
        if (memcmp(p,attrs[0]+4,4)) { err=2; goto bad; }
        p+=4;
    } else if (op==2 || op==6) {
        int len=sdp_sequence(&p,end);
        if (len<0) goto bad;
        const uint8_t *limit=p+len;
        while (p<limit) {
            unsigned tag=*p++;
            if (tag<0x19 || tag>0x1c || tag==0x1b) goto bad;
            int size=1<<(tag-0x18);
            if (limit-p<size) goto bad;
            if ((size>=4 && sdp_u16(p)) || (size==16 && memcmp(p+4,suffix,12))) hit=0;
            unsigned uuid=sdp_u16(p+(size>2?2:0));
            if (uuid!=0x1200 && uuid!=0x1002) hit=0;
            p+=size;
        }
    } else goto bad;
    if (end-p<3) goto bad;
    unsigned max=sdp_u16(p);
    p+=2;
    if (!max) goto bad;
    if (op==2) {
        if (end-p!=1 || *p) { err=5; goto bad; }
        out[0]=3; out[4]=5+4*hit;
        out[5]=out[7]=0; out[6]=out[8]=hit;
        if (hit) memcpy(out+9,attrs[0]+4,4);
        out[9+4*hit]=0;
    } else {
        int len=sdp_sequence(&p,end);
        if (len<0 || max<7) goto bad;
        const uint8_t *limit=p+len;
        unsigned mask=0;
        while (p<limit) {
            int tag=*p++;
            if ((tag!=9 && tag!=10) || limit-p<(tag==9?2:4)) goto bad;
            unsigned lo=sdp_u16(p), hi=tag==9?lo:sdp_u16(p+2);
            if (lo>hi) goto bad;
            for (unsigned i=0;i<sizeof(attrs)/sizeof(*attrs);i++)
                if (lo<=sdp_u16(attrs[i]) && sdp_u16(attrs[i])<=hi) mask|=1u<<i;
            p+=tag==9?2:4;
        }
        uint8_t list[SDP_PDU_CAP]={0x35,0,0x35,0};
        unsigned total=op==6 && hit && mask?4:2;
        for (unsigned i=0;hit && (mask>>i);i++) if (mask & (1u<<i)) {
            list[total++]=9;
            memcpy(list+total,attrs[i],2); total+=2;
            memcpy(list+total,attrs[i]+3,attrs[i][2]); total+=attrs[i][2];
        }
        list[1]=total-2;
        if (op==6 && total>2) list[3]=total-4;
        unsigned off=0;
        if (end-p==2 && p[0]==1 && p[1] && p[1]<total) off=p[1];
        else if (end-p!=1 || *p) { err=5; goto bad; }
        unsigned take=total-off>max?max:total-off;
        int more=off+take<total;
        out[0]=op+1; out[4]=3+take+more;
        out[5]=0; out[6]=take;
        memcpy(out+7,list+off,take);
        out[7+take]=more;
        if (more) out[8+take]=off+take;
    }
    *matched=hit;
    return 5+out[4];
bad:
    out[0]=1; out[4]=2; out[5]=0; out[6]=err;
    return 7;
}

static struct {
    pthread_t thread;
    atomic_int stop;
    int fd;
    uint8_t peer[6];
} sdp_ram={.fd=-1};

static void *sdp_worker(void *unused)
{
    (void)unused;
    int64_t deadline=bt_now()+30000;
    int fd=-1, accepts=0, seen=0, replies=0, matches=0, rc=0;
    while (!atomic_load(&sdp_ram.stop) && bt_now()<deadline && seen<64 && accepts<16) {
        struct pollfd ev={fd<0?sdp_ram.fd:fd,POLLIN,0};
        if (poll(&ev,1,25)<0) { if (errno==EINTR) continue; rc=-errno; break; }
        if (!ev.revents) continue;
        if (fd<0) {
            if (!(ev.revents&POLLIN)) { rc=-EIO; break; }
            struct hid_l2addr addr={0};
            socklen_t len=sizeof(addr);
            fd=accept(sdp_ram.fd,(struct sockaddr *)&addr,&len);
            if (fd<0) { if (errno==EAGAIN || errno==EINTR) continue; rc=-errno; break; }
            accepts++;
            if (!hid_same_peer(&addr,len,sdp_ram.peer) || hid_nonblock(fd)) {
                close(fd); fd=-1;
            }
            continue;
        }
        if (ev.revents&POLLIN) {
            uint8_t req[672], out[SDP_PDU_CAP];
            ssize_t n=recv(fd,req,sizeof(req),0);
            if (n<0 && (errno==EINTR || errno==EAGAIN)) continue;
            if (n>0) {
                int match=0, len=sdp_reply(req,(size_t)n,out,&match);
                seen++;
                if (len && !(rc=hid_send(fd,out,(size_t)len))) {
                    replies++; matches+=match; continue;
                }
            }
        }
        close(fd); fd=-1;
    }
    if (fd>=0) close(fd);
    report("SDP pinned_requests=%d replies=%d matches=%d rc=%d",seen,replies,matches,rc);
    return NULL;
}

static int sdp_begin(const uint8_t peer[6])
{
    if (sdp_ram.fd>=0) return -EBUSY;
    // The kernel assigns BT_SECURITY_SDP at bind. Device ID is public,
    // even before SSP, so verify the peer address before reading requests.
    struct hid_l2addr addr={.family=HID_BT_FAMILY,.psm=1};
    int fd=socket(HID_BT_FAMILY,SOCK_SEQPACKET,0);
    if (fd<0) return -errno;
    int rc=hid_nonblock(fd);
    if (!rc && (bind(fd,(struct sockaddr *)&addr,sizeof(addr)) || listen(fd,2))) rc=-errno;
    if (!rc) {
        sdp_ram.fd=fd;
        memcpy(sdp_ram.peer,peer,6);
        atomic_store(&sdp_ram.stop,0);
        rc=-pthread_create(&sdp_ram.thread,NULL,sdp_worker,NULL);
    }
    if (rc) { close(fd); sdp_ram.fd=-1; }
    return rc;
}

static void sdp_end(void)
{
    if (sdp_ram.fd<0) return;
    atomic_store(&sdp_ram.stop,1);
    pthread_join(sdp_ram.thread,NULL);
    close(sdp_ram.fd);
    sdp_ram.fd=-1;
}
