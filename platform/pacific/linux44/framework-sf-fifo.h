// SPDX-License-Identifier: GPL-2.0-only
// The private RAM trace monitor and the SurfaceFlinger leader are siblings.
// No target, priority or duration comes from the trace trigger.
#include <sys/resource.h>

enum { SF_FIFO_POLICY=SCHED_FIFO|SCHED_RESET_ON_FORK, SF_FIFO_PRIO=2 };
static struct {
    int dir,pid,parent,policy,nice,active;
} sf_trial={.dir=-1};

static int sf_budget_is(const char *path,const char *expected) {
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return 0;
    char buf[32];
    ssize_t n=read(fd,buf,sizeof buf);
    close(fd);
    return n==(ssize_t)strlen(expected) && !memcmp(buf,expected,n);
}

static int sf_budget(void) {
    return sf_budget_is("/proc/sys/kernel/sched_rt_period_us","1000000\n") &&
           sf_budget_is("/proc/sys/kernel/sched_rt_runtime_us","950000\n");
}

// Pin /proc/PID across both captures. A recycled PID cannot revalidate
// through the old directory. Match all four UIDs and the actual executable.
static int sf_leader(int dir,int pid,int parent) {
    struct stat want,got;
    if(dir<0 || pid<=1 || geteuid()!=0 || parent<=1 || getppid()!=parent ||
       stat("/system/bin/surfaceflinger",&want) || !S_ISREG(want.st_mode) ||
       fstatat(dir,"exe",&got,0) || want.st_dev!=got.st_dev || want.st_ino!=got.st_ino)
        return 0;
    int fd=openat(dir,"status",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return 0;
    char b[2048],tag[72];
    ssize_t n=read(fd,b,sizeof b-1);
    close(fd);
    if(n<=0)return 0;
    b[n]=0;
    snprintf(tag,sizeof tag,"\nTgid:\t%d\n",pid);
    if(!strstr(b,tag))return 0;
    snprintf(tag,sizeof tag,"\nPid:\t%d\nPPid:\t%d\n",pid,parent);
    return strstr(b,tag) && strstr(b,"\nUid:\t1000\t1000\t1000\t1000\n");
}

static int sf_find(void) {
    DIR *proc=opendir("/proc");
    if(!proc)return 0;
    sf_trial.parent=getppid();
    int found=0;
    struct dirent *e;
    while((e=readdir(proc))) {
        char *end;
        long pid=strtol(e->d_name,&end,10);
        if(*end || pid<=1 || pid>4194304)continue;
        int d=openat(dirfd(proc),e->d_name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_DIRECTORY);
        if(d<0)continue;
        if(!sf_leader(d,(int)pid,sf_trial.parent)){close(d);continue;}
        if(found){close(d);found=0;break;}
        sf_trial.dir=d;
        sf_trial.pid=(int)pid;
        found=1;
    }
    closedir(proc);
    if(!found)return 0;
    int policy=sched_getscheduler(sf_trial.pid);
    if((policy&~SCHED_RESET_ON_FORK)!=SCHED_OTHER)return 0;
    sf_trial.policy=policy;
    errno=0;
    sf_trial.nice=getpriority(PRIO_PROCESS,sf_trial.pid);
    return !errno && sf_trial.nice>=-20 && sf_trial.nice<=19;
}

static int sf_policy(int policy,int priority) {
    struct sched_param sp={0};
    return sf_leader(sf_trial.dir,sf_trial.pid,sf_trial.parent) &&
           sched_getscheduler(sf_trial.pid)==policy &&
           !sched_getparam(sf_trial.pid,&sp) && sp.sched_priority==priority;
}

static int sf_matches(int policy,int priority) {
    if(!sf_policy(policy,priority))return 0;
    errno=0;
    return getpriority(PRIO_PROCESS,sf_trial.pid)==sf_trial.nice && !errno;
}

#if TEST_PROFILE_SF_SPLIT
#include "framework-sf-split.h"
#endif

// Restore before any trace output or error check. If an independent caller
// changed the policy, never overwrite its choice.
static void sf_restore(void) {
    if(sf_trial.active && sf_policy(SF_FIFO_POLICY,SF_FIFO_PRIO)) {
        struct sched_param normal={0};
        if(!sched_setscheduler(sf_trial.pid,sf_trial.policy,&normal))sf_trial.active=0;
    }
#if TEST_PROFILE_SF_SPLIT
    split_restore();
#endif
}

static int sf_enter(int index) {
    if(index!=1 && index!=2)return 1;
    if(!sf_budget() || !sf_matches(sf_trial.policy,0))return 0;
#if TEST_PROFILE_SF_SPLIT
    if(!split_enter(index) || !sf_matches(sf_trial.policy,0) || !sf_budget()) {
        sf_restore();
        return 0;
    }
#else
    if(index==1)return 1;
#endif
    struct sched_param rt={.sched_priority=SF_FIFO_PRIO};
    if(sched_setscheduler(sf_trial.pid,SF_FIFO_POLICY,&rt)){sf_restore();return 0;}
    sf_trial.active=1;
    if(sf_matches(SF_FIFO_POLICY,SF_FIFO_PRIO))return 1;
    sf_restore();
    return 0;
}

static int sf_leave(int index) {
    if(index!=1 && index!=2)return 1;
    int fifo=index==2;
#if TEST_PROFILE_SF_SPLIT
    fifo=1;
    int matched=split_mask(0)==SF_CPUS && split_mask(1)==(index==1?ALL_CPUS:WARP_CPUS);
#endif
    if(fifo)sf_restore();
    int restored=!sf_trial.active && sf_matches(sf_trial.policy,0);
#if TEST_PROFILE_SF_SPLIT
    if(!split_leave(index,matched))restored=0;
#endif
    int ok=restored && sf_budget();
    dprintf(2,"sf_fifo trace=%d fifo=%d policy=%d nice=%d restored=%d ok=%d\n",
            index,fifo,sf_trial.policy,sf_trial.nice,restored,ok);
    if(index==2 && restored){close(sf_trial.dir);sf_trial.dir=-1;}
    return ok;
}
