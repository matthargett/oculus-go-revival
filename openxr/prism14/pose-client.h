// SPDX-License-Identifier: GPL-3.0-only
// Single-process diagnostic client. The app never opens a device node.
#pragma once
#include <sys/socket.h>
#include <sys/un.h>
#include <stddef.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#include "pose.h"
static_assert(sizeof(PosePacket)==48,"pose ABI");
namespace motion {
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static int fd=-1;
static int64_t retry,queried,lastDisplayTime;
static PosePacket packet;
static XrQuaternionf last={0,0,0,1};
static bool active;
static uint32_t seq;
static thread_local bool measured;

inline int openSocket() {
    struct sockaddr_un addr{};
    addr.sun_family=AF_UNIX;
    memcpy(addr.sun_path+1,POSE_SOCKET,sizeof(POSE_SOCKET)-1);
    int s=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(s<0)return -1;
    struct ucred peer{};
    socklen_t n=sizeof(peer);
    if(connect(s,reinterpret_cast<struct sockaddr*>(&addr),offsetof(struct sockaddr_un,sun_path)+sizeof(POSE_SOCKET)) ||
       getsockopt(s,SOL_SOCKET,SO_PEERCRED,&peer,&n) || n!=sizeof(peer) || peer.uid!=1000) {
        close(s);return -1;
    }
    return s;
}
inline bool request() {
    if(fd==-1 && (fd=openSocket())==-1)return false;
    pollfd p={fd,POLLIN,0};
    return send(fd,"P",1,MSG_DONTWAIT|MSG_NOSIGNAL)==1 && poll(&p,1,3)>0 &&
        (p.revents&POLLIN) && recv(fd,&packet,sizeof(packet),MSG_DONTWAIT|MSG_TRUNC)==sizeof(packet) &&
        packet.magic==POSE_MAGIC;
}
inline void sample(int64_t displayTime,XrQuaternionf *q) {
    pthread_mutex_lock(&mutex);
    int64_t now=hxp::nowNs();
    bool same=displayTime && displayTime==lastDisplayTime && now-queried<=POSE_MAX_AGE;
    if(!same && now>=retry && now-queried>=1000000) {
        lastDisplayTime=displayTime;
        if(!request()) {
            if(fd!=-1)close(fd);
            fd=-1;
            packet={};
            retry=now+200000000;
        }
        queried=now=hxp::nowNs();
    }
    bool fresh=poseFresh(&packet,now);
    if(fresh)last={packet.x,packet.y,packet.z,packet.w};
    *q=last;
    measured=fresh;
    if(active!=fresh || (++seq%120)==1) {
        LOG("XR_MOTION peer=%d phase=%u tracked=%d sample=%u age_us=%lld quat=%.5f,%.5f,%.5f,%.5f",
            fd!=-1,packet.phase,fresh,packet.samples,
            packet.gyroNs?(long long)((now-packet.gyroNs)/1000):-1LL,
            last.x,last.y,last.z,last.w);
    }
    active=fresh;
    pthread_mutex_unlock(&mutex);
}
inline void stop() {
    pthread_mutex_lock(&mutex);
    if(fd!=-1)close(fd);
    fd=-1;retry=queried=lastDisplayTime=0;seq=0;packet={};
    last={0,0,0,1};active=measured=false;
    pthread_mutex_unlock(&mutex);
}
}
bool pacificMotionSupported() {
    XrQuaternionf unused;
    motion::sample(0,&unused);
    return motion::measured;
}
bool pacificMotionTracked(){return motion::measured;}
