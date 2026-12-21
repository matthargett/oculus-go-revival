// SPDX-License-Identifier: GPL-2.0-only
// Only the opt-in activity guest on the temporary Pacific RAM boot.
#if !TEST_ACTIVITIES || !TEST_COMPOSER || !TEST_ZYGOTE || !TEST_SERVICES || !ALLOCATOR
#error Display profiling requires the activities display lab
#endif
#include <linux/magic.h>
#include <sys/vfs.h>
#include <time.h>

#define PROFILE_TRACE "/sys/kernel/tracing"
#define PROFILE_LOGS "/data/pacific-profile"
#define PROFILE_COUNTER "/sys/class/kgsl/kgsl-3d0/perfcounter"

static void prepare_profile(void) {
    // Verify the root-owned ramdisk payload before enabling any diagnostics.
    // The same /framework-ld directory is bind-mounted at /linkerconfig.
    struct stat st;
    int fd=open("/framework-ld/pacific-counters",O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    check(fd>=0 && !fstat(fd,&st) && S_ISREG(st.st_mode) && !st.st_uid &&
          st.st_nlink==1 && st.st_size==PROFILE_BYTES && !(st.st_mode&0022));
    digest(fd,PROFILE_BYTES,PROFILE_HASH);
    close(fd);

    // The kernel-owned KGSL class link leads to the device sysfs tree.
    // Setting this global boolean can power-cycle the GPU. Do this once,
    // before the first Android display client and the read-only sysfs bind.
    struct statfs fs;
    fd=open(PROFILE_COUNTER,O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    check(fd>=0 && !fstatfs(fd,&fs) && fs.f_type==SYSFS_MAGIC &&
          !fstat(fd,&st) && !st.st_uid && S_ISREG(st.st_mode));
    check(write(fd,"1\n",2)==2);
    close(fd);
    fd=open(PROFILE_COUNTER,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    char value[8];
    check(fd>=0 && read(fd,value,sizeof(value))==2 && !memcmp(value,"1\n",2));
    close(fd);
    logmsg("profile kgsl counters enabled=1\n");
}

static int profile_output(int directory,const char *name) {
    int fd=openat(directory,name,O_WRONLY|O_CLOEXEC|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
    check(fd>=0 && !fchown(fd,0,2000) && !fchmod(fd,0640));
    return fd;
}

static void profile_write(int trace,const char *name,const char *value) {
    int fd=openat(trace,name,O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_TRUNC);
    if(fd<0 || write(fd,value,strlen(value))!=(ssize_t)strlen(value)) {
        logmsg("cannot configure trace %s errno=%d\n",name,errno);
        _exit(7);
    }
    close(fd);
}

#if TEST_PROFILE_SF_FIFO
#include "framework-sf-fifo.h"
#endif

static void capture_trace(int trace,int reports,int index) {
    profile_write(trace,"tracing_on","0");
    profile_write(trace,"trace","\n");
    char name[24];
    snprintf(name,sizeof(name),"trace%d",index);
    int output=profile_output(reports,name);
#if TEST_PROFILE_SF_FIFO
    if(index==1)check(sf_find() && !atexit(sf_restore));
#endif
    profile_write(trace,"tracing_on","1");
#if TEST_PROFILE_SF_FIFO
    if(!sf_enter(index)) {
        sf_restore();
        profile_write(trace,"tracing_on","0");
        dprintf(2,"sf_fifo trace=%d rejected\n",index);
        exit(7);
    }
#endif
    struct timespec left={2,500000000};
    int rc;
    do { rc=nanosleep(&left,&left); } while(rc && errno==EINTR);
#if TEST_PROFILE_SF_FIFO
    if(!sf_leave(index)) {
        sf_restore();
        rc=-1;
    }
#endif
    profile_write(trace,"tracing_on","0");
    check(!rc);
    int input=openat(trace,"trace",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    check(input>=0);
    char buf[16384];
    const int limit=24*1024*1024;
    int total=0;
    while(total<limit) {
        size_t size=(size_t)(limit-total)<sizeof(buf)?(size_t)(limit-total):sizeof(buf);
        ssize_t n=read(input,buf,size);
        if(!n)break;
        check(n>0 && write(output,buf,n)==n);
        total+=n;
    }
    close(input);
    check(!close(output));
    dprintf(2,"%s trace=%d bytes=%d\n",total==limit?"capped":"finished",index,total);
}

static void trace_monitor(int trace,int reports) {
    int inbox=open("/data/local/tmp",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    check(inbox>=0);
    for(int index=1;index<=8;index++) {
        // A shell-owned empty trigger. Never open or parse guest trace input.
        const char *name="pacific-trace";
        struct stat st;
        for(;;) {
            usleep(100000);
            if(!fstatat(inbox,name,&st,AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) &&
               st.st_uid==2000 && st.st_nlink==1 && !st.st_size && !unlinkat(inbox,name,0))break;
        }
        capture_trace(trace,reports,index);
    }
}

static void start_profile(void) {
    const unsigned long flags=MS_NOSUID|MS_NODEV|MS_NOEXEC;
    struct statfs fs;
    check(!statfs("/data",&fs) && fs.f_type==TMPFS_MAGIC);
    check(!mkdir(PROFILE_LOGS,0700));
    int reports=open(PROFILE_LOGS,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    check(reports>=0 && !fchown(reports,0,2000) && !fchmod(reports,0750));
    check(!mount("tracefs",PROFILE_TRACE,"tracefs",flags,"mode=0711"));
    int trace=open(PROFILE_TRACE,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    check(trace>=0 && !fstatfs(trace,&fs) && fs.f_type==TRACEFS_MAGIC);
    profile_write(trace,"tracing_on","0");
    profile_write(trace,"trace_clock","mono");
    profile_write(trace,"buffer_size_kb","2048");
    // Android's graphics tag. Only root and the system group can write.
    int marker=openat(trace,"trace_marker",O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    check(marker>=0 && !fchown(marker,0,1000) && !fchmod(marker,0620));
    close(marker);
    const char *events[]={
        "mdss/mdp_commit","mdss/tracing_mark_write","mdss/mdp_video_underrun_done",
        "kgsl/adreno_cmdbatch_queued","kgsl/adreno_cmdbatch_submitted","kgsl/adreno_cmdbatch_retired",
        "kgsl/kgsl_mmu_pagefault","vmscan/mm_vmscan_direct_reclaim_begin",
        "vmscan/mm_vmscan_direct_reclaim_end",NULL};
    for(const char **ev=events;*ev;++ev) {
        char file[96];
        snprintf(file,sizeof(file),"events/%s/enable",*ev);
        profile_write(trace,file,"1");
    }

    for(int i=0;i<2;++i) {
        int output=profile_output(reports,i?"trace-log":"counters");
        pid_t child=fork();
        check(child>=0);
        if(!child) {
            check(!clearenv() && !prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL));
            check(dup2(output,1)==1 && dup2(output,2)==2);
            for(int f=3;f<1024;++f)if(!i || (f!=trace && f!=reports && f!=logfd))close(f);
            if(i){trace_monitor(trace,reports);_exit(0);}
            execl("/linkerconfig/pacific-counters","pacific-counters","--watch","8",(char*)NULL);
            dprintf(2,"counters failed errno=%d\n",errno);
            _exit(4);
        }
        close(output);
    }
    close(reports);
    close(trace);
}
