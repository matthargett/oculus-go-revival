// SPDX-License-Identifier: GPL-2.0-only
// Host-only socketpair. Creates synthetic TLVs, no vendor files or device nodes.
#define _GNU_SOURCE
#define _DARWIN_C_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static void report(const char *fmt, ...) { (void)fmt; }
static int mock_open(const char *name, int flags, ...);
#define open mock_open
#include "probe-bt.h"
#undef open

static uint8_t patch_data[13208], config_data[1960], adjusted[1960];
static unsigned adjusted_size;
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
static uint8_t board[7];
static size_t board_len;
#endif
static int mock_open(const char *name, int flags, ...)
{
    assert(flags == (O_RDONLY|O_CLOEXEC));
    FILE *f=tmpfile();
    assert(f);
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
    if (!strcmp(name,"/bt-host"))
        assert(fwrite(board,1,board_len,f)==board_len);
    else
#endif
    if (!strcmp(name,"/lib/firmware/rampatch_tlv_3.2.tlv"))
        assert(fwrite(patch_data,1,sizeof patch_data,f)==sizeof patch_data);
    else {
        assert(!strcmp(name,"/lib/firmware/nvm_tlv_3.2.bin"));
        assert(fwrite(config_data,1,sizeof config_data,f)==sizeof config_data);
    }
    rewind(f);
    int fd=dup(fileno(f));
    assert(fd >= 0);
    fclose(f);
    return fd;
}
static void fixture(void)
{
    patch_data[0]=1; patch_data[1]=0x94; patch_data[2]=0x33;
    patch_data[16]=8;
    patch_data[18]=2;
    patch_data[19]=3;
    config_data[0]=2; config_data[1]=0xa4; config_data[2]=7;
    config_data[4]=2; config_data[6]=6;
    memset(config_data+16,0x7e,6);
    config_data[22]=17; config_data[24]=3;
    config_data[34]=0x82; config_data[36]=14;
    config_data[37]=27; config_data[39]=1;
    config_data[49]=1;
    config_data[50]=52;
    uint16_t len=sizeof config_data-62;
    config_data[52]=(uint8_t)len;
    config_data[53]=(uint8_t)(len>>8);
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
    board_len=6;
    assert(!bt_have_local());
    memset(board,0xff,sizeof board);
    assert(!bt_have_local());
    for (unsigned i=0;i<sizeof board;i++) board[i]=(uint8_t)(10+i);
    board_len=5;
    assert(!bt_have_local());
    board_len=7;
    assert(!bt_have_local());
    board_len=6;
    assert(bt_have_local() && !memcmp(bt_local,board,6));
    unsigned offset=18;
#else
    unsigned offset=0;
#endif
    memcpy(adjusted,config_data,sizeof adjusted);
    int n=bt_config(adjusted,sizeof adjusted);
    assert(n==(int)(sizeof config_data-18+offset) && (bt_le32(adjusted)>>8)==(unsigned)n-4);
    adjusted_size=(unsigned)n;
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
    assert(adjusted[4]==2 && !memcmp(adjusted+16,board,6));
#endif
    assert(adjusted[4+offset]==17 && adjusted[16+offset]==2 && adjusted[18+offset]==0);
    assert(adjusted[19+offset]==27 && adjusted[31+offset]==0);
    assert(!memchr(adjusted,0x7e,(size_t)n));
    uint8_t bad[sizeof adjusted];
    for (int i=0; i<(int)sizeof config_data;i++) {
        memcpy(bad,config_data,sizeof bad);
        assert(bt_config(bad,i)<0);
    }
    memcpy(bad,config_data,sizeof bad);
    bad[53]=0xff;
    assert(bt_config(bad,sizeof bad)<0);
    memcpy(bad,config_data,sizeof bad);
    bad[50]=17;
    assert(bt_config(bad,sizeof bad)<0);
    memcpy(bad,config_data,sizeof bad);
    bad[4]=3;
    assert(bt_config(bad,sizeof bad)<0);
    memcpy(bad,config_data,sizeof bad);
    bad[50]=2;
    assert(bt_config(bad,sizeof bad)<0);
}

static void send_event(int fd,const uint8_t *p, size_t n)
{
    // Force independent H4 type, event header and payload writes.
    assert(write(fd,p,1)==1);
    assert(write(fd,p+1,n-1)==(ssize_t)n-1);
}

static void *controller(void *arg)
{
    int fd=*(int *)arg;
    int64_t until=bt_now()+3000;
    unsigned stage=0,pos=0;
    while (stage < 7) {
        uint8_t pkt[259];
        assert(!bt_exact(fd,pkt,4,0,until));
        assert(pkt[0]==1);
        assert(!bt_exact(fd,pkt+4,pkt[3],0,until));
        unsigned op=bt_le16(pkt+1);
        if (!stage) {
            assert(op==BT_EDL && pkt[3]==1 && pkt[4]==0x19);
            uint8_t event[]={4,0xff,14,0,2,8,0,0,0,0,0,2,3,0,0,0,0};
            send_event(fd,event,sizeof event);
            stage++;
        } else if (stage<=2) {
            const uint8_t *data=stage==1 ? patch_data : adjusted;
            unsigned total=stage==1 ? sizeof patch_data : adjusted_size;
            assert(op==BT_EDL && pkt[4]==0x1e && pkt[5]<=243 && pkt[5]+2==pkt[3]);
            assert(pkt[5] && pos+pkt[5]<=total && !memcmp(data+pos,pkt+6,pkt[5]));
            pos+=pkt[5];
            if (stage==1 && pos==total) {
                assert(pkt[5]==86);
                uint8_t preamble=0x80;
                assert(write(fd,&preamble,1)==1);
            }
            uint8_t event[]={4,0xff,3,0,4,0};
            send_event(fd,event,sizeof event);
            if (pos==total) {
                stage++;
                pos=0;
                if (stage==2) continue; // final patch packet has no command complete
            }
        } else {
            static const unsigned ops[]={0x0c03,0x1001,0x1003,0x1005};
            static const uint8_t sizes[]={0,8,8,7};
            assert(op==ops[stage-3] && !pkt[3]);
            uint8_t ev[15]={4,0x0e,(uint8_t)(4+sizes[stage-3]),1,pkt[1],pkt[2],0};
            ev[7]=8;
            ev[10]=4;
            send_event(fd,ev,ev[2]+3);
            stage++;
            continue;
        }
        // Model opaque trailing EDL credits. They cannot acknowledge a
        // segment, even when the next H4 command has already been sent.
        uint8_t cc[]={4,0x0e,4,1,0,0,0};
        send_event(fd,cc,sizeof cc);
    }
    return NULL;
}

int main(void)
{
    (void)probe_bt;
    fixture();
    int fds[2];
    assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fds));
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,controller,&fds[1]));
    struct bt_link link={fds[0],bt_now()+3000};
    assert(!bt_bootstrap(&link));
    assert(!pthread_join(thread,NULL));
    uint8_t rejected[]={4,0xff,3,0,4,1}, tlv[]={0x1e,1,0};
    send_event(fds[1],rejected,sizeof rejected);
    assert(bt_command(&link,BT_EDL,tlv,sizeof tlv,NULL,0)==-EIO);
    uint8_t noisy[]={0x80,0x80};
    assert(write(fds[1],noisy,sizeof noisy)==2);
    assert(bt_exchange(&link,BT_EDL,tlv,sizeof tlv,NULL,0,1)==-EPROTO);
    assert(write(fds[1],noisy,1)==1);
    assert(bt_command(&link,BT_EDL,tlv,sizeof tlv,NULL,0)==-EPROTO);
    uint8_t bad[]={4,0x0e,4,1,3,12,1};
    send_event(fds[1],bad,sizeof bad);
    assert(bt_command(&link,0x0c03,NULL,0,NULL,0)==-EIO);
    bad[4]=4; bad[6]=0;
    send_event(fds[1],bad,sizeof bad);
    assert(bt_command(&link,0x0c03,NULL,0,NULL,0)==-EIO);
    link.until=bt_now()+15;
    assert(bt_command(&link,0x0c03,NULL,0,NULL,0)==-ETIMEDOUT);
    close(fds[0]); close(fds[1]);
    puts("Pacific Bluetooth H4, TLV bounds, volatile settings and errors passed");
}
