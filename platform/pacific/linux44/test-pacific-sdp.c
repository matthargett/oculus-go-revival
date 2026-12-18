// SPDX-License-Identifier: GPL-2.0-only
// Host packets and simulated listener only. No Bluetooth adapter needed.
// cc -std=gnu11 -Wall -Wextra -Werror -O2 -pthread -I../../../input test-pacific-sdp.c -o /tmp/go-sdp
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/socket.h>
static int64_t now;
static int64_t bt_now(void) { return now; }
static ssize_t fake_send(int, const void *, size_t, int);
#define report(...) ((void)printf(__VA_ARGS__), (void)puts(""))
#define send fake_send
#include "probe-hid.h"

static int opens, reads, sends, fail_bind;
static const uint8_t pin[]={1,2,3,4,5,6};
static const uint8_t search[]={2,0x23,0x45,0,8, 0x35,3,0x19,0x12,0, 0,1,0};
static const uint8_t handle[]={3,0x23,0x45,0,9, 0,1,0,1,0,1,0,1,0};

static int fake_socket(int family, int type, int proto)
{
    assert(family==31 && type==SOCK_SEQPACKET && !proto);
    return open("/dev/null",O_RDWR);
}
static int fake_bind(int fd,const struct sockaddr *p,socklen_t n)
{
    assert(fd>=0 && n==sizeof(struct hid_l2addr) && ((const struct hid_l2addr*)p)->psm==1);
    if (fail_bind) { errno=EADDRINUSE; return -1; }
    return 0;
}
static int fake_listen(int fd,int q) { assert(fd>=0 && q>0); return 0; }
static int fake_accept(int fd,struct sockaddr *p,socklen_t *n)
{
    assert(fd>=0 && *n==sizeof(struct hid_l2addr));
    struct hid_l2addr *addr=(void *)p;
    addr->family=31;
    if (++opens==2) memcpy(addr->addr,pin,6);
    return open("/dev/null",O_RDWR);
}
static int fake_poll(struct pollfd *ev,int n,int timeout)
{
    assert(n==1 && timeout==25);
    now+=timeout;
    if (sends) return 0;
    ev->revents=POLLIN;
    return 1;
}
static ssize_t fake_recv(int fd,void *buf,size_t n,int flags)
{
    assert(fd>=0 && n>=sizeof(search) && !flags && opens==2);
    memcpy(buf,search,sizeof(search));
    reads++;
    return sizeof(search);
}
static ssize_t fake_send(int fd,const void *buf,size_t n,int flags)
{
    assert(fd>=0 && flags==MSG_NOSIGNAL && n==sizeof(handle) && !memcmp(buf,handle,n));
    sends++;
    return (ssize_t)n;
}
#define socket fake_socket
#define bind fake_bind
#define listen fake_listen
#define accept fake_accept
#define poll fake_poll
#define recv fake_recv
#include "probe-sdp.h"

int main(void)
{
    (void)&probe_hid; (void)&probe_hid_listen;
    int hit;
    uint8_t out[SDP_PDU_CAP];
    int n=sdp_reply(search,sizeof(search),out,&hit);
    assert(hit && n==(int)sizeof(handle) && !memcmp(out,handle,sizeof(handle)));
    const uint8_t attr[]={4,3,1,0,15, 0,1,0,1,0,255,0x35,6,9,2,1,9,2,2,0};
    const uint8_t ids[]={5,3,1,0,17,0,14,0x35,12, 9,2,1,9,0x28,0x33,9,2,2,9,0,0x86,0};
    n=sdp_reply(attr,sizeof(attr),out,&hit);
    assert(hit && n==(int)sizeof(ids) && !memcmp(out,ids,sizeof(ids)));
    uint8_t all[]={6,1,2,0,15,0x35,3,0x19,0x12,0, 255,255,0x35,5,0x0a,0,0,255,255,0,0};
    uint8_t full[SDP_PDU_CAP];
    n=sdp_reply(all,20,full,&hit);
    assert(hit && n==84 && full[0]==7 && full[4]==79 && full[6]==76 && full[7]==0x35);
    assert(full[8]==74 && full[9]==0x35 && full[10]==72 && !full[83]);
    assert(!memcmp(full+54,ids+9,12));
    const uint8_t tail[]={9,2,4,0x28,1,9,2,5,9,0,2};
    assert(!memcmp(full+72,tail,sizeof(tail)));
    all[10]=0; all[11]=7;
    int off=0;
    do {
        n=sdp_reply(all,20+!!off,out,&hit);
        assert(hit && n==5+out[4] && out[6] && out[6]<=7 && off+out[6]<=76);
        assert(!memcmp(full+7+off,out+7,out[6]));
        off+=out[6];
        if (off==76) { assert(!out[n-1]); break; }
        assert(out[n-2]==1 && out[n-1]==off);
        all[4]=16; all[19]=1; all[20]=(uint8_t)off;
    } while (1);
    all[20]=255;
    assert(sdp_reply(all,21,out,&hit)==7 && !hit && out[6]==5);
    all[4]=15; all[19]=0; all[8]=0x11;
    assert(sdp_reply(all,20,out,&hit)==10 && !hit && out[6]==2 && out[8]==0);
    for (unsigned i=0; i<20; i++) {
        all[4]=(uint8_t)(i-5);
        n=sdp_reply(all,i,out,&hit);
        assert(!hit && (i<5 ? n==0 : n==7 && out[0]==1));
    }
    all[4]=15; all[8]=0x12;
    for (unsigned i=0;i<20;i++) for (unsigned j=0;j<256;j++) {
        uint8_t saved=all[i]; all[i]=(uint8_t)j;
        n=sdp_reply(all,20,out,&hit);
        assert(n>=7 && n<=SDP_PDU_CAP && n==5+out[4]);
        all[i]=saved;
    }
    fail_bind=1;
    assert(sdp_begin(pin)==-EADDRINUSE);
    sdp_end();
    fail_bind=0;
    sdp_ram.fd=fake_socket(31,SOCK_SEQPACKET,0);
    memcpy(sdp_ram.peer,pin,6);
    sdp_worker(NULL);
    assert(now==30000 && opens==2 && reads==1 && sends==1);
    close(sdp_ram.fd); sdp_ram.fd=-1;
    assert(!sdp_begin(pin) && sdp_begin(pin)==-EBUSY);
    sdp_end(); sdp_end();
    puts("Pinned Device ID SDP tests passed.");
}
