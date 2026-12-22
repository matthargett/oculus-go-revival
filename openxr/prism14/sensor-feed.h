// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "sensor-wire.h"
static int stream=-1;
static int64_t nextNs[2];
static struct SensorRate rates;
static unsigned drops;
static void sensorStart(void) {
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0,pair))return;
    // Fork before opening the hardware or pose sockets. The HAL inherits
    // no raw character device FDs. Failure leaves private tracking available.
    pid_t pid=fork();
    if(pid==0){
        close(pair[0]);
        if(dup2(pair[1],3)<0 || fcntl(3,F_SETFD,0))_exit(126);
        if(pair[1]!=3)close(pair[1]);
        execl("/linkerconfig/pacific-sensors","pacific-sensors","--feed",(char*)NULL);
        _exit(127);
    }
    close(pair[1]);
    if(pid<0){close(pair[0]);return;}
    stream=pair[0];
    report("XR_HAL child=%d",pid);
}
static void sensorControl(struct pollfd *fd) {
    if(!fd->revents || stream<0)return;
    struct SensorRate req;
    if(recv(stream,&req,sizeof(req),MSG_TRUNC|MSG_DONTWAIT)!=sizeof(req)){
        report("XR_HAL channel closed dropped=%u",drops);
        close(stream);
        stream=fd->fd=-1;
        return;
    }
    for(int i=0;i<2;i++)if(req.period[i]!=rates.period[i])nextNs[i]=0;
    rates=req;
    if(req.flush){
        struct SensorSample ack={.flush=req.flush};
        if(send(stream,&ack,sizeof(ack),MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof(ack)){
            // Never silently lose a completion, and never block the IMU.
            close(stream);stream=fd->fd=-1;
            report("XR_HAL flush channel full");
        }
    }
}
static void sensorEmit(Fusion *f,int i,Vec input,int64_t timestamp) {
    if(stream<0 || !rates.period[i] || timestamp<nextNs[i])return;
    int64_t step=rates.period[i];
    if(!nextNs[i] || timestamp-nextNs[i]>=step)nextNs[i]=timestamp;
    nextNs[i]+=step;
    Vec head=i?vmul(fromRaw(pacificGyro,vsub(input,f->bias)),scale):
               vmul(fromRaw(pacificAccel,f->accel),9.807f/1024.f);
    // Native portrait screen. Monado Android/Cardboard maps (x,y,z)
    // back to (-y,x,z) in the HMD frame, for both sensors.
    struct SensorSample out={.ns=timestamp,.axis={head.y,-head.x,head.z},
        .kind=i,.ready=!i || f->calibrated};
    if(send(stream,&out,sizeof(out),MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof(out))++drops;
}
