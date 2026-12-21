// SPDX-License-Identifier: GPL-2.0-only
// Host fixtures only. All process, filesystem and scheduler calls are mocked.
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef SCHED_RESET_ON_FORK
#define SCHED_RESET_ON_FORK 0x40000000
#endif

static int parent,leader,uid,stale,cursor,cap,mock_policy,mock_priority,nice_value,calls,denied;
static DIR *mock_proc(const char *path) {
    assert(!strcmp(path,"/proc"));
    cursor=0;
    return (DIR*)&cursor;
}
static struct dirent *mock_next(DIR *dir) {
    static struct dirent item;
    assert(dir==(DIR*)&cursor);
    if(cursor++)return NULL;
    strcpy(item.d_name,"77");
    return &item;
}
static int mock_exe(int dir,const char *path,struct stat *st) {
    assert(!strcmp(path,dir==0?"/system/bin/surfaceflinger":"exe"));
    st->st_mode=S_IFREG;
    st->st_dev=9;
    st->st_ino=dir && stale?2:1;
    return 0;
}
static int mock_open(int dir,const char *name,int flags) {
    assert(flags&O_NOFOLLOW);
    if(dir==8 && !strcmp(name,"77"))return 9;
    if(dir==9 && !strcmp(name,"status"))return 10;
    if(!strcmp(name,"/proc/sys/kernel/sched_rt_period_us"))return 11;
    assert(!strcmp(name,"/proc/sys/kernel/sched_rt_runtime_us"));
    return 12;
}
static ssize_t mock_read(int fd,char *buf,size_t len) {
    if(fd==10)return snprintf(buf,len,"Name:\tsurfaceflinger\nTgid:\t%d\nPid:\t77\n"
               "PPid:\t%d\nUid:\t%d\t1000\t1000\t1000\n",leader,parent,uid);
    return snprintf(buf,len,"%d\n",fd==11?1000000:cap);
}
static int mock_set(int pid,int mode,const struct sched_param *sp) {
    assert(pid==77);
    if(++calls==denied){errno=EPERM;return -1;}
    mock_policy=mode;
    mock_priority=sp->sched_priority;
    return 0;
}
#define opendir mock_proc
#define readdir mock_next
#define closedir(d) ((void)(d))
#undef dirfd
#define dirfd(d) 8
#define stat(path,st) mock_exe(0,path,st)
#define fstatat(dir,path,st,flags) mock_exe(dir,path,st)
#define open(path,flags) mock_open(0,path,flags)
#define openat mock_open
#define read mock_read
#define close(fd) ((void)(fd))
#define geteuid() 0
#define getppid() 42
#define getpriority(where,pid) nice_value
#define sched_getscheduler(pid) mock_policy
#define sched_getparam(pid,sp) ((sp)->sched_priority=mock_priority,0)
#define sched_setscheduler mock_set
#include "framework-sf-fifo.h"

static void reset(void) {
    sf_trial.dir=-1;
    sf_trial.active=stale=mock_priority=calls=denied=0;
    parent=42;
    leader=77;
    uid=1000;
    cap=950000;
    mock_policy=SCHED_OTHER;
    nice_value=-8;
}

int main(void) {
    for(int reset_flag=0;reset_flag<=1;reset_flag++) {
        reset();
        mock_policy|=reset_flag?SCHED_RESET_ON_FORK:0;
        int initial=mock_policy;
        assert(sf_find() && sf_enter(1) && sf_leave(1) && !calls);
        assert(sf_enter(2) && mock_policy==(SCHED_FIFO|SCHED_RESET_ON_FORK) && mock_priority==2);
        assert(sf_leave(2) && mock_policy==initial && !mock_priority && !sf_trial.active);
        for(int i=3;i<=8;i++)assert(sf_enter(i) && sf_leave(i));
        sf_restore();
        assert(calls==2);
    }
    reset();leader=7;assert(!sf_find());
    reset();parent=73;assert(!sf_find());
    reset();uid=2000;assert(!sf_find());
    reset();mock_policy=SCHED_FIFO;assert(!sf_find());
    reset();assert(sf_find());cap=-1;assert(!sf_enter(2) && !calls);
    reset();assert(sf_find());nice_value=-6;assert(!sf_enter(2) && !calls);
    reset();assert(sf_find());stale=1;assert(!sf_enter(2) && !calls);
    reset();assert(sf_find());denied=1;assert(!sf_enter(2) && !sf_trial.active);
    reset();assert(sf_find() && sf_enter(2));cap=-1;
    assert(!sf_leave(2) && !sf_trial.active && mock_policy==SCHED_OTHER);
    reset();assert(sf_find() && sf_enter(2));denied=2;
    assert(!sf_leave(2) && sf_trial.active);
    sf_restore();assert(!sf_trial.active && calls==3 && mock_policy==SCHED_OTHER);
    reset();assert(sf_find() && sf_enter(2));stale=1;
    assert(!sf_leave(2) && calls==1);
    reset();assert(sf_find() && sf_enter(2));mock_priority=1;
    assert(!sf_leave(2) && calls==1);
    return 0;
}
