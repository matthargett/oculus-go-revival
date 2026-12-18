// SPDX-License-Identifier: GPL-2.0-only
// Exercise management event parsing on a private host datagram pair.
// The test never attaches an adapter or sends a Bluetooth command.
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __APPLE__
#define SOCK_NONBLOCK 0
#define SOCK_CLOEXEC 0
#endif
#define PACIFIC_BT_MGMT 1
static void report(const char *fmt, ...) { (void)fmt; }
#include "probe-bt.h"

static void emit(int fd, uint8_t code, const void *args, uint8_t len)
{
    uint8_t msg[261]={code,0,2,0,len,0};
    if (len) memcpy(msg+6,args,len);
    assert(send(fd,msg,len+6,0)==len+6);
}

static void expect(int fd, uint8_t op, const void *args, uint8_t len)
{
    uint8_t msg[261];
    assert(recv(fd,msg,sizeof msg,MSG_DONTWAIT)==6+len);
    assert(bt_le16(msg)==op && bt_le16(msg+2)==2 && bt_le16(msg+4)==len);
    assert(!memcmp(msg+6,args,len));
}

int main(void)
{
    const uint8_t peer[]={1,2,3,4,5,6};
    assert(!bt_valid_address(NULL));
    assert(!bt_valid_address((uint8_t[6]){0}));
    assert(!bt_valid_address((uint8_t[6]){255,255,255,255,255,255}));
    assert(bt_valid_address(peer));

    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_DGRAM,0,pair));
    struct bt_mgmt m={.fd=pair[0],.index=2,.peer=peer};
    uint8_t found[]={1,2,3,4,5,6,0,0,0,0,0,0,10,0,
                     9,0x10,2,0,0x4c,0x05,0xe6,0x0c,0x01,0x01};
    assert(bt_mgmt_candidate(found,sizeof found));
    for (unsigned i=0;i<sizeof found;i++) assert(!bt_mgmt_candidate(found,i));
    found[20]=1;
    assert(!bt_mgmt_candidate(found,sizeof found));
    found[20]=0xe6; found[18]=2;
    assert(!bt_mgmt_candidate(found,sizeof found));
    found[18]=0x4c; found[6]=1;
    assert(!bt_mgmt_candidate(found,sizeof found));
    found[6]=0; found[8]=4;
    assert(!bt_mgmt_candidate(found,sizeof found));
    found[8]=0; found[14]=10;
    assert(!bt_mgmt_candidate(found,sizeof found));
    found[14]=9;

    uint8_t reversed[]={6,5,4,3,2,1,0,0,0,0,0,0,5,0,4,0x0d,8,5,0};
    m.scanning=1;
    assert(!bt_mgmt_event(&m,GO_ME_FOUND,reversed,sizeof reversed,GO_MC_START));
    assert(m.reports==1 && m.reverse==1 && m.pads==1 && !m.seen);
    m.scanning=0;
    emit(pair[1],GO_ME_ADDED,NULL,0);
    assert(!bt_mgmt_wait(&m,0,50));
    uint8_t info[]={GO_MC_READ_INFO,0,0,1,1,1,1,1,1,0,0,0,0,0,0,0,0xc1,0,0,0};
    emit(pair[1],GO_ME_COMPLETE,info,sizeof info);
    assert(!bt_mgmt_wait(&m,GO_MC_READ_INFO,50) && m.settings==0xc1);
    memset(info+3,0,6);
    emit(pair[1],GO_ME_COMPLETE,info,sizeof info);
    assert(bt_mgmt_wait(&m,GO_MC_READ_INFO,50)==-EADDRNOTAVAIL);

    uint8_t req[]={1,2,3,4,5,6,0,3}, confirm[12]={1,2,3,4,5,6},
            ack[]={GO_MC_PAIR,0,0,1,2,3,4,5,6,0};
    assert(bt_mgmt_event(&m,GO_ME_CONFIRM,confirm,sizeof confirm,GO_MC_PAIR)==-EACCES);
    confirm[7]=1; confirm[0]=9;
    assert(!bt_mgmt_event(&m,GO_ME_CONFIRM,confirm,sizeof confirm,GO_MC_PAIR));
    assert(recv(pair[1],info,sizeof info,MSG_DONTWAIT)<0 && errno==EAGAIN);

    uint8_t start[]={GO_MC_START,0,0},stop[]={GO_MC_STOP,0,0},kind=1;
    emit(pair[1],GO_ME_COMPLETE,start,sizeof start);
    found[0]=9;
    emit(pair[1],GO_ME_FOUND,found,sizeof found);
    found[0]=1;
    emit(pair[1],GO_ME_FOUND,found,sizeof found);
    emit(pair[1],GO_ME_COMPLETE,stop,sizeof stop);
    confirm[0]=1;
    emit(pair[1],GO_ME_CONFIRM,confirm,sizeof confirm);
    emit(pair[1],GO_ME_COMPLETE,ack,sizeof ack);
    assert(!bt_mgmt_pair(&m) && m.seen && !m.incompatible);
    expect(pair[1],GO_MC_START,&kind,1);
    expect(pair[1],GO_MC_STOP,&kind,1);
    expect(pair[1],GO_MC_PAIR,req,sizeof req);
    expect(pair[1],GO_MC_CONFIRM,req,7);

    m.seen=0;
    found[18]=0;
    emit(pair[1],GO_ME_COMPLETE,start,sizeof start);
    emit(pair[1],GO_ME_FOUND,found,sizeof found);
    emit(pair[1],GO_ME_COMPLETE,stop,sizeof stop);
    assert(bt_mgmt_pair(&m)<0 && !m.seen && m.incompatible);
    expect(pair[1],GO_MC_START,&kind,1);
    expect(pair[1],GO_MC_STOP,&kind,1);
    assert(recv(pair[1],info,sizeof info,MSG_DONTWAIT)<0 && errno==EAGAIN);

    ack[3]=9;
    emit(pair[1],GO_ME_COMPLETE,ack,sizeof ack);
    assert(bt_mgmt_wait(&m,GO_MC_PAIR,50)==-EPROTO);
    close(pair[0]); close(pair[1]);
    puts("Pacific Bluetooth management discovery, identity filter and pairing events passed");
}
