// SPDX-License-Identifier: GPL-2.0-only
// Host test of the producer, using a datagram pair for macOS compatibility.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
#include "fusion.h"
#ifdef __APPLE__
// Only used in sensorStart(), which this host test never invokes.
#define SOCK_CLOEXEC 0
#define SOCK_NONBLOCK 0
#endif
static void report(const char *msg,...){(void)msg;}
#include "sensor-feed.h"

static int client;
static void configure(int64_t accelNs,int64_t gyroNs,int flush){
    struct SensorRate request={{accelNs,gyroNs},flush};
    assert(send(client,&request,sizeof(request),0)==sizeof(request));
    struct pollfd p={.fd=stream,.revents=POLLIN};
    sensorControl(&p);
}
static struct SensorSample pop(void){
    struct SensorSample s;
    assert(recv(client,&s,sizeof(s),MSG_DONTWAIT)==sizeof(s));
    return s;
}
static void empty(void){
    struct SensorSample s;
    assert(recv(client,&s,sizeof(s),MSG_DONTWAIT)==-1 && errno==EAGAIN);
}
int main(void){
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_DGRAM,0,pair));
    stream=pair[0];client=pair[1];
    Fusion f={.pacific=1,.calibrated=1,.bias={1,2,3},.accel={0,-1024,0}};
    Vec gyroRaw={11,22,33};
    int64_t t=1000000000;
    sensorEmit(&f,0,f.accel,t);
    empty();
    configure(5000000,10000000,0);
    for(int i=0;i<10;i++){
        sensorEmit(&f,0,f.accel,t+i*1000000);
        sensorEmit(&f,1,gyroRaw,t+i*1000000);
    }
    configure(5000000,10000000,2);
    struct SensorSample a=pop(),g=pop(),a2=pop(),ack=pop();
    assert(a.ns==t && !a.kind && a.ready && fabsf(a.axis[0]-9.807f)<1e-5f);
    assert(a.axis[1]==0 && a.axis[2]==0);
    assert(g.ns==t && g.kind==1 && g.ready && !g.flush);
    assert(fabsf(g.axis[0]+scale*20)<1e-6f);
    assert(fabsf(g.axis[1]+scale*10)<1e-6f);
    assert(fabsf(g.axis[2]+scale*30)<1e-6f);
    assert(a2.ns==t+5000000 && !a2.kind);
    assert(ack.flush==2);
    empty();
    configure(0,0,0);
    sensorEmit(&f,0,f.accel,t+10000000);
    sensorEmit(&f,1,gyroRaw,t+10000000);
    empty();
    configure(0,5000000,0);
    f.calibrated=0;
    sensorEmit(&f,1,gyroRaw,t+10000000);
    assert(!pop().ready);
    // A stalled client cannot block the fusion loop.
    for(int i=0;i<10000;++i)sensorEmit(&f,1,gyroRaw,t+15000000+i*5000000LL);
    assert(drops>0);
    close(client);
    close(stream);
    puts("PASS axes, units, bias, rate, flush, disable, quality and backpressure");
}
