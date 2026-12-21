// SPDX-License-Identifier: Apache-2.0
// Passive MDSS vsync sample, for a Pacific activity guest. Does not enable
// or disable callbacks. No callbacks means the physical rate is unknown.
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FB "/sys/devices/virtual/graphics/fb0/"
#define LIMIT 384
struct record { uint64_t vsync, read_at; int hz; };

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static int read_attr(int fd, char buf[64]) {
    if (fd<0 || lseek(fd,0,SEEK_SET)) return -1;
    ssize_t n=read(fd,buf,63);
    if (n<=0) return -1;
    buf[n]=0;
    return 0;
}

static int rate(int fd) {
    char buf[64];
    int hz=0;
    if (!read_attr(fd,buf) && sscanf(buf,"%d",&hz)==1) return hz;
    return 0;
}

int main(void) {
    int flags=O_RDONLY|O_CLOEXEC|O_NOFOLLOW;
    int vsync=open(FB "vsync_event",flags);
    if (vsync<0) { perror("vsync_event"); return 1; }
    int fps=open(FB "dynamic_fps",flags);
    struct pollfd f={ .fd=vsync,.events=POLLPRI };
    char buf[64];
    struct record data[LIMIT];
    int n=0, polls=0;
    uint64_t start=now(), t=start;
    // Drain the initial (possibly stale) value, and wait for new edges.
    if (!start || read_attr(vsync,buf)) { perror("initial read"); return 1; }
    while (n<LIMIT && t-start<UINT64_C(4000000000) && ++polls<=1024) {
        int count=poll(&f,1,100);
        t=now();
        if (count<0 && errno==EINTR) continue;
        if (!count) continue;
        if (count<0 || !(f.revents&POLLPRI) || read_attr(vsync,buf)) break;
        uint64_t stamp=0;
        if (sscanf(buf,"VSYNC=%" SCNu64,&stamp)!=1 || stamp<start ||
            (n>0 && data[n-1].vsync>=stamp)) continue;
        data[n++]=(struct record){stamp,now(),rate(fps)};
    }
    close(vsync);
    if (fps>=0) close(fps);
    printf("MDSS BEGIN %" PRIu64 "\n",start);
    for (int i=0;i<n;i++)
        printf("MDSS %" PRIu64 " %" PRIu64 " %d\n",data[i].vsync,data[i].read_at,data[i].hz);
    printf("MDSS END %d\n",n);
    return n<2;
}
