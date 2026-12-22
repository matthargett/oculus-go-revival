// SPDX-License-Identifier: GPL-2.0-only
// Diagnostic for the 4.4 RAM guest. The optional HAL uses an inherited socketpair.
#include <android/log.h>
#include <stddef.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <stdarg.h>
#include <stdio.h>
#include "fusion.h"
static void report(const char *fmt,...) {
    va_list a;
    va_start(a,fmt);
    __android_log_vprint(ANDROID_LOG_INFO,"PacificIMU",fmt,a);
    va_end(a);
}
#include "probe-imu.h"
#ifdef PACIFIC_IMU_SENSOR_HAL
#include "sensor-feed.h"
#endif
_Static_assert(sizeof(PosePacket)==48,"pose ABI");
static volatile sig_atomic_t done;
static void stop(int signo) { (void)signo;done=1; }

static int listener(void) {
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_path="\0" POSE_SOCKET};
    if(fd<0)return -1;
    if(bind(fd,(struct sockaddr*)&addr,offsetof(struct sockaddr_un,sun_path)+sizeof(POSE_SOCKET)) ||
       listen(fd,6)) {close(fd);return -1;}
    return fd;
}
static int allow(int fd) {
    struct ucred c;
    socklen_t n=sizeof(c);
    if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&c,&n) || n!=sizeof(c) || c.uid<10000 || c.uid>=20000)
        return 0;
    const char *dirs[]={"/data/user/0/org.gorevival.xr14.","/data/data/org.gorevival.xr14."};
    const char *pkg[]={"gles","vulkan","dawn",
#ifdef PACIFIC_IMU_MONADO_PROBE
        // Temporary activity lab only, after verifying the local APK and signer.
        "monado",
#endif
    };
    for(int d=0;d<2;++d)for(size_t i=0;i<sizeof(pkg)/sizeof(pkg[0]);++i) {
        char path[96];
        snprintf(path,sizeof(path),"%s%s",dirs[d],pkg[i]);
        struct stat s;
        if(!lstat(path,&s) && S_ISDIR(s.st_mode) && s.st_uid==c.uid)return 1;
    }
#ifdef PACIFIC_IMU_MONADO_SERVICE
    const char *service[]={
        "/data/user/0/org.freedesktop.monado.openxr_runtime",
        "/data/data/org.freedesktop.monado.openxr_runtime"
    };
    for(size_t i=0;i<sizeof(service)/sizeof(service[0]);++i){
        struct stat s;
        if(!lstat(service[i],&s) && S_ISDIR(s.st_mode) && s.st_uid==c.uid)return 1;
    }
#endif
#ifdef PACIFIC_IMU_HELLO_XR
    // Disposable test guest only. Keep the peer credentials check and
    // restrict additions to the two exact verified hello_xr installs.
    const char *hello[]={
        "/data/user/0/org.khronos.openxr.hello_xr.vulkan",
        "/data/user/0/org.khronos.openxr.hello_xr.opengles",
        "/data/data/org.khronos.openxr.hello_xr.vulkan",
        "/data/data/org.khronos.openxr.hello_xr.opengles"
    };
    for(size_t i=0;i<sizeof(hello)/sizeof(hello[0]);++i) {
        struct stat s;
        if(!lstat(hello[i],&s) && S_ISDIR(s.st_mode) && s.st_uid==c.uid)return 1;
    }
#endif
    return 0;
}
static int handle(struct pollfd *fds,Fusion *f) {
    if(fds[2].revents&POLLIN) {
        int c=accept4(fds[2].fd,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
        if(c>=0) {
            if(allow(c)) {
                int k=3;
                while(k<6 && fds[k].fd!=-1)++k;
                if(k<6){fds[k].fd=c; c=-1;report("XR pose peer accepted");}
            } else report("XR pose peer denied");
            if(c>=0)close(c);
        }
    }
    for(int i=3;i<6;++i)if(fds[i].fd>=0 && fds[i].revents) {
        int fd=fds[i].fd;
        unsigned char op[2];
        if(recv(fd,op,2,MSG_DONTWAIT)!=1 || op[0]!='P' ||
           send(fd,&f->packet,sizeof(PosePacket),MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof(PosePacket)) {
            close(fd);fds[i].fd=-1;
        }
    }
    return 0;
}
#ifdef PACIFIC_IMU_ARRIVALS
// Private lab counters. Timestamp is at device IRQ. No raw motion values.
struct Arrival {
    uint64_t last;
    unsigned long long worst,lag;
    unsigned long hist[202],n,over,back;
};
static struct Arrival arrivals[2];
static void arrival(int index,uint64_t t,uint64_t received) {
    struct Arrival *a=&arrivals[index];
    if(a->last) {
        if(t<=a->last)++a->back;
        else {
            uint64_t d=t-a->last;
            if(d>1500000)++a->over;
            if(d>a->worst)a->worst=d;
        }
    }
    a->last=t;
    uint64_t lag=received-t;
    if(lag>a->lag)a->lag=lag;
    unsigned long i=(lag+99999)/100000;
    ++a->hist[i<201?i:201];
    ++a->n;
}
static void logArrival(uint64_t now) {
    for(int i=0;i<2;++i) {
        struct Arrival *a=&arrivals[i];
        unsigned long bucket=0,total=0;
        while(bucket<201){
            total+=a->hist[bucket];
            if(total*100>=99*a->n)break;
            ++bucket;
        }
        report("XR_ARRIVAL t=%llu gyro=%d n=%lu gap=%lu backward=%lu max_ns=%llu age100us=%lu lag_ns=%llu",
            (unsigned long long)now,i,a->n,a->over,a->back,a->worst,bucket,a->lag);
        uint64_t last=a->last;
        *a=(struct Arrival){.last=last};
    }
}
#endif
static int sample(int fd,int gyroInput,Fusion *f) {
    unsigned char b[512];
    ssize_t count=read(fd,b,sizeof(b));
    if(count<0 && (errno==EAGAIN || errno==EINTR))return 1;
    if(count<(ssize_t)sizeof(struct minisensor_event))return 0;
    struct minisensor_event event;
    memcpy(&event,b,sizeof(event));
#ifdef PACIFIC_IMU_ARRIVALS
    uint64_t received=imu_time();
    if(!event.timestamp || event.timestamp>received ||
#else
    if(!event.timestamp || event.timestamp>imu_time() ||
#endif
       count!=(ssize_t)(sizeof(event)+event.len))return 0;
    // The 4.4 minisensor driver emits a four-byte fence on each side of
    // suspend. Invalidate both streams, wait for fresh pairs on resume.
    if(event.len==4 && (event.type==minisensor_event_pm_suspend_fence ||
                         event.type==minisensor_event_pm_resume_fence)) {
#ifdef PACIFIC_IMU_ARRIVALS
        arrivals[0].last=arrivals[1].last=0;
#endif
        discontinuity(f);
        return 1;
    }
    if(event.len!=7 || event.type!=minisensor_event_data)return 0;
#ifdef PACIFIC_IMU_ARRIVALS
    arrival(gyroInput,event.timestamp,received);
#endif
    int16_t v[3];
    memcpy(v,b+sizeof(event),sizeof(v));
    if(gyroInput) {
        Vec raw=compensate(f,(Vec){v[0],v[1],v[2]},(int8_t)b[sizeof(event)+6]);
        gyro(f,raw,event.timestamp);
#ifdef PACIFIC_IMU_SENSOR_HAL
        sensorEmit(f,1,raw,event.timestamp);
#endif
    } else {
        accel(f,(Vec){v[0]>>4,v[1]>>4,v[2]>>4},event.timestamp);
#ifdef PACIFIC_IMU_SENSOR_HAL
        sensorEmit(f,0,f->accel,event.timestamp);
#endif
    }
    return 1;
}
static void announce(const Fusion *f) {
    const char *msg[]={"hold still facing level ahead for one second",
        "tilt nose UP 25-40 degrees and hold", "return to LEVEL and hold",
        "turn LEFT 25-40 degrees while level and hold", "return to CENTER and hold",
        "TRACKING active", "tracking reset, face level ahead and hold still for one second"};
    report("XR_IMU phase=%u resets=%u %s",f->packet.phase,f->packet.resets,
           f->calibrated && f->packet.phase==LOST?"waiting for contiguous samples":msg[f->packet.phase]);
    if(f->packet.phase==TRACK) {
        const Basis *g=&f->gyroMap,*a=&f->accelMap;
        report("XR_IMU gyro axes %.0f %.0f %.0f / %.0f %.0f %.0f / %.0f %.0f %.0f bias %.2f %.2f %.2f",
               g->x.x,g->x.y,g->x.z,g->y.x,g->y.y,g->y.z,g->z.x,g->z.y,g->z.z,f->bias.x,f->bias.y,f->bias.z);
        report("XR_IMU accel right %.3f %.3f %.3f up %.3f %.3f %.3f",
               a->x.x,a->x.y,a->x.z,a->y.x,a->y.y,a->y.z);
    }
}
int main(int argc,char **argv) {
    if(getuid()!=1000 || argc!=2 || (strcmp(argv[1],"--observe") && strcmp(argv[1],"--calibrate")
                                     && strcmp(argv[1],"--supervised"))) {
        report("Expected system UID 1000 and --observe, --calibrate or --supervised");
        return 2;
    }
    int observe=!strcmp(argv[1],"--observe");
    signal(SIGTERM,stop); signal(SIGINT,stop); signal(SIGHUP,stop);
    struct imu_device sensor[]={
        {.name="bmi055-gyro",.id=0x0f,.start=2,.length=7,.ctrl=imu_gyro,.nctrl=8,.fd=-1},
        {.name="bmi055-accel",.id=0xfa,.start=2,.length=7,.ctrl=imu_accel,.nctrl=8,.fd=-1}
    };
#ifdef PACIFIC_IMU_SENSOR_HAL
    enum { numFds=7 };
#else
    enum { numFds=6 };
#endif
    struct pollfd fds[numFds];
    for(int i=0;i<numFds;++i)fds[i]=(struct pollfd){.fd=-1,.events=POLLIN};
#ifdef PACIFIC_IMU_SENSOR_HAL
    if(!strcmp(argv[1],"--calibrate") && !access("/linkerconfig/pacific-sensors",X_OK)) {
        signal(SIGCHLD,SIG_IGN);
        sensorStart();
        fds[6].fd=stream;
    }
#endif
    int rc=1;
    if(!observe && (fds[2].fd=listener())<0){report("pose socket errno=%d",errno);goto out;}
    for(int i=0;i<2;++i){
        char path[80];
        snprintf(path,sizeof(path),"/dev/%s",sensor[i].name);
        sensor[i].fd=open(path,O_RDWR|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        struct stat st;
        if(sensor[i].fd<0 || fstat(sensor[i].fd,&st) || !S_ISCHR(st.st_mode) ||
           major(st.st_rdev)!=10 || imu_start(sensor+i)) {
            report("%s startup failure errno=%d",sensor[i].name,errno);
            goto out;
        }
        fds[i].fd=sensor[i].fd;
    }
    Fusion f={.pacific=!strcmp(argv[1],"--calibrate")};
    reset(&f,0);
#ifdef PACIFIC_CALIBRATION
    if(f.pacific)report("XR_IMU Pacific BMI055 factory matrices, live gyro bias");
#ifdef PACIFIC_THERMAL
    if(f.pacific)report("XR_IMU Pacific BMI055 thermal compensation active");
#endif
#else
    if(f.pacific)report("XR_IMU Pacific BMI055 nominal matrices, live gyro bias");
#endif
    unsigned counts[2]={};
    uint64_t begin=imu_time(),last=begin;
    int warm=1;
    if(!observe)announce(&f);
    while(!done) {
        int result=poll(fds,numFds,100);
        if(result<0 && errno==EINTR)continue;
        if(result<0)goto out;
        uint64_t now=imu_time();
        unsigned old=f.packet.phase;
        for(int i=0;i<2;++i)if(fds[i].revents) {
            if(!(fds[i].revents&POLLIN) || !sample(fds[i].fd,!i,&f)) {
                report("invalid IRQ, stopping");
                goto out;
            }
            ++counts[i];
        }
        if(warm && now-begin>150000000) {
            warm=0;reset(&f,0);
        }
        if(!observe && old!=f.packet.phase)announce(&f);
        if(!observe)handle(fds,&f);
#ifdef PACIFIC_IMU_SENSOR_HAL
        sensorControl(&fds[6]);
#endif
        if(now-last>=1000000000) {
#ifdef PACIFIC_IMU_ARRIVALS
            logArrival(now);
#endif
            report("XR_IMU span_ms=%llu gyro=%u accel=%u phase=%u fresh=%d resets=%u",
                   (unsigned long long)((now-last)/1000000),counts[0],counts[1],
                   f.packet.phase,poseFresh(&f.packet,imu_time()),f.packet.resets);
            if(!observe && f.calibrated)
                report("XR_IMU samples=%u quat=%.5f,%.5f,%.5f,%.5f age_us=%lld temp=%.2f trims=%u rejects=%u reason=%s gyro_spread=%.3f accel_spread=%.3f delta_counts=%.3f",
                       f.packet.samples,f.packet.x,f.packet.y,f.packet.z,f.packet.w,
                       f.packet.gyroNs?(long long)((imu_time()-f.packet.gyroNs)/1000):-1LL,
                       f.temperature,f.trims,f.rejects,f.reason?f.reason:"warming",
                       f.gyroSpread,f.accelSpread,f.deltaCounts);
            if(!counts[0] || !counts[1]) {
                if(observe)goto out;
                if(f.packet.phase!=LOST)discontinuity(&f);
            }
            if(observe && now-begin>=3000000000ULL)break;
            counts[0]=counts[1]=0;last=now;
        }
    }
    rc=0;
out:
    for(int i=2;i<numFds;++i)if(fds[i].fd>=0)close(fds[i].fd);
    for(int i=1;i>=0;--i)imu_stop(sensor+i);
    report("XR_IMU reader stopped result=%d",rc);
    return rc;
}
