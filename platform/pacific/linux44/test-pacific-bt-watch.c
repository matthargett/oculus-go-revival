// SPDX-License-Identifier: GPL-2.0-only
// Feed synthetic, event-only HCI records to the diagnostic. No adapters.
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
#define PACIFIC_BT_WATCH 1
static void report(const char *fmt, ...) { (void)fmt; }
#include "probe-bt.h"

int main(void)
{
    struct bt_watch w={-1,-1,-1,-1,-1,-1,-1,-1,-1};
    const uint8_t peer[]={1,2,3,4,5,6};
    uint8_t conn[]={4,3,11,0,0xd2,1,1,2,3,4,5,6,1,0};
    uint8_t cap[]={4,50,9,1,2,3,4,5,6,3,0,4};
    uint8_t auth[]={4,6,3,0,0xd2,1}, cipher[]={4,8,4,0,0xd2,1,1};
    uint8_t mode[]={4,20,6,0,0xd2,1,2,48,0};
    uint8_t cmd[]={4,15,4,0,1,6,4}, down[]={4,5,4,0,0xd2,1,0x13};
    for (unsigned n=0;n<sizeof conn;n++) bt_watch_event(&w,peer,conn,n);
    conn[6]=0;
    bt_watch_event(&w,peer,conn,sizeof conn);
    assert(w.handle==-1);
    conn[6]=1;
    bt_watch_event(&w,peer,conn,sizeof conn);
    assert(w.handle==0x1d2 && w.mode==0);
    cap[3]=9;
    bt_watch_event(&w,peer,cap,sizeof cap);
    assert(w.peer_auth==-1);
    cap[3]=1;
    bt_watch_event(&w,peer,cap,sizeof cap);
    assert(w.peer_auth==4);
    bt_watch_event(&w,peer,auth,sizeof auth);
    bt_watch_event(&w,peer,cipher,sizeof cipher);
    bt_watch_event(&w,peer,mode,sizeof mode);
    assert(!w.auth && w.cipher==1 && w.mode==2 && w.interval==48);
    cmd[5]=5;
    bt_watch_event(&w,peer,cmd,sizeof cmd);
    assert(w.cmd_status==-1);
    down[4]++;
    bt_watch_event(&w,peer,down,sizeof down);
    assert(w.reason==-1);
    down[4]--;
    bt_watch_event(&w,peer,down,sizeof down);
    assert(w.down==0 && w.reason==0x13 && w.cmd_status==-1);
    cmd[5]=6;
    bt_watch_event(&w,peer,cmd,sizeof cmd);
    assert(w.cmd_status==-1);
    w.down=w.reason=-1;
    bt_watch_event(&w,peer,cmd,sizeof cmd);
    down[6]=0x16;
    bt_watch_event(&w,peer,down,sizeof down);
    assert(!w.down && w.reason==0x16 && !w.cmd_status);

    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_DGRAM,0,pair));
    assert(send(pair[1],conn,sizeof conn,0)==sizeof conn);
    assert(send(pair[1],down,sizeof down,0)==sizeof down);
    bt_watch_finish(pair[0],peer);
    close(pair[1]);
    puts("Pacific HCI observer filtered identity, mode, ACL, host and remote disconnects");
}
