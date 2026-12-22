// SPDX-License-Identifier: GPL-2.0-only
// First-frame checks for locally prepared AVC IDRs. Recovery shell only.
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
static void report(const char *fmt,...) {
    va_list ap;
    va_start(ap,fmt);
    vprintf(fmt,ap);
    va_end(ap);
    putchar('\n');
}
static struct avc_header {
    char magic[4];
    uint32_t width,height,bytes;
    uint64_t checksum;
} avc;
_Static_assert(sizeof(avc)==24,"AVC header ABI");
static unsigned char avc_frame[4*1024*1024];

#define PACIFIC_AVC_PROBE 1
#include "probe-venus.h"
#include "probe-venus-frame.h"

static int load(const char *path) {
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if (fd<0) return 0;
    struct stat st;
    int ok=!fstat(fd,&st) && S_ISREG(st.st_mode) &&
        read(fd,&avc,sizeof(avc))==sizeof(avc) && !memcmp(avc.magic,"AVC1",4) &&
        avc.bytes>4 && avc.bytes<=sizeof(avc_frame) &&
        st.st_size==(off_t)(sizeof(avc)+avc.bytes) &&
        ((avc.width==640 && avc.height==640) ||
         (avc.width==1920 && (avc.height==1080 || avc.height==2160)) ||
         (avc.width==3840 && (avc.height==1920 || avc.height==2160)) ||
         (avc.width==4300 && avc.height==4300)) &&
        read(fd,avc_frame,avc.bytes)==(ssize_t)avc.bytes &&
        !memcmp(avc_frame,"\0\0\0\1",4);
    close(fd);
    return ok;
}

static int memory_ok(void) {
    FILE *f=fopen("/proc/meminfo","r");
    if (!f) return 0;
    char line[128];
    unsigned kb=0;
    while (fgets(line,sizeof(line),f) && sscanf(line,"MemAvailable: %u kB",&kb)!=1) {}
    fclose(f);
    report("venus available_kib=%u ION_limit=%u",kb,VF_LIMIT);
    return kb>=512*1024;
}

int main(int argc,char **argv) {
    struct utsname u;
    struct timespec before,after;
    setvbuf(stdout,NULL,_IONBF,0);
    if (argc!=2 || getuid()!=2000 || geteuid()!=2000 || uname(&u) ||
        strcmp(u.release,"4.4.302-pacific") || access("/dev/block/bootdevice",F_OK)==0 ||
        clock_gettime(CLOCK_MONOTONIC,&before)) return 2;
    if (!load(argv[1])) {report("venus invalid private AVC fixture"); return 3;}
    report("venus AVC input=%s %ux%u AU=%u",argv[1],avc.width,avc.height,avc.bytes);
    if (!memory_ok()) return 4;
    probe_venus_frame();
    if (clock_gettime(CLOCK_MONOTONIC,&after)) return 5;
    report("venus AVC complete elapsed_ms=%.3f",(after.tv_sec-before.tv_sec)*1000.0+
           (after.tv_nsec-before.tv_nsec)/1e6);
    return 0;
}
