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
#if TEST_PROFILE_SF_SPLIT
static int tasks,duplicate,bad_name,wrong_app,wrong_uid,stale_app,bad_tid,wrong_policy;
static int sf_mask,warp_mask,sets,refuse;
static DIR *mock_tasks(int fd) {assert(fd==14);tasks=0;return (DIR*)&tasks;}
static int mock_uid(struct stat *st){st->st_uid=10023;st->st_mode=S_IFDIR;return 0;}
static int mock_package(const char *path,struct stat *st) {
    assert(!strcmp(path,"/data/user/0/org.gorevival.xr14.vulkan"));
    mock_uid(st);
    if(wrong_uid)st->st_uid++;
    return 0;
}
#ifndef CPU_SETSIZE
typedef unsigned int cpu_set_t;
#define CPU_ZERO(s) (*(s)=0u)
#define CPU_SETSIZE 8
#define CPU_SET(i,s) (*(s)|=1u<<(i))
#define CPU_ISSET(i,s) ((*(s)&(1u<<(i)))!=0)
#endif
static int mock_getcpus(int tid,size_t size,cpu_set_t *s) {
    assert((tid==77 || tid==99) && size==sizeof *s);
    int mask=tid==77?sf_mask:warp_mask;
    CPU_ZERO(s);
    for(int i=0;i<5;++i)if(mask&(1<<i))CPU_SET(i,s);
    return 0;
}
static int mock_setcpus(int tid,size_t size,const cpu_set_t *s) {
    assert((tid==77 || tid==99) && size==sizeof *s);
    if(++sets==refuse){errno=EINVAL;return -1;}
    int mask=0;
    for(int i=0;i<CPU_SETSIZE;++i)if(CPU_ISSET(i,s)){assert(i<4);mask|=1<<i;}
    assert(mask==15 || mask==(tid==77?3:12));
    if(tid==77)sf_mask=mask;
    else warp_mask=mask;
    return 0;
}
#endif
static DIR *mock_proc(const char *path) {
    assert(!strcmp(path,"/proc"));
    cursor=0;
    return (DIR*)&cursor;
}
static struct dirent *mock_next(DIR *dir) {
    static struct dirent item;
#if TEST_PROFILE_SF_SPLIT
    if(dir==(DIR*)&tasks) {
        if(tasks>=1+duplicate)return NULL;
        strcpy(item.d_name,tasks++?"100":"99");
        return &item;
    }
    if(cursor==1){++cursor;strcpy(item.d_name,"88");return &item;}
#endif
    assert(dir==(DIR*)&cursor);
    if(cursor++)return NULL;
    strcpy(item.d_name,"77");
    return &item;
}
static int mock_exe(int dir,const char *path,struct stat *st) {
#if TEST_PROFILE_SF_SPLIT
    if(dir==13 || !strcmp(path,"/system/bin/app_process64")){
        st->st_mode=S_IFREG;st->st_dev=9;st->st_ino=dir && stale_app?5:4;
        return 0;
    }
#endif
    assert(!strcmp(path,dir==0?"/system/bin/surfaceflinger":"exe"));
    st->st_mode=S_IFREG;
    st->st_dev=9;
    st->st_ino=dir && stale?2:1;
    return 0;
}
static int mock_open(int dir,const char *name,int flags) {
    assert(flags&O_NOFOLLOW);
#if TEST_PROFILE_SF_SPLIT
    if(dir==8 && !strcmp(name,"88"))return 13;
    if(dir==9 && !strcmp(name,"cmdline"))return -1;
    if(dir==13 && !strcmp(name,"task"))return 14;
    if(dir==14 && (!strcmp(name,"99") || !strcmp(name,"100")))return 15;
    if(dir==13 && !strcmp(name,"cmdline"))return 16;
    if(dir==15 && !strcmp(name,"comm"))return 17;
    if(dir==13 && !strcmp(name,"status"))return 18;
    if(dir==15 && !strcmp(name,"status"))return 19;
#endif
    if(dir==8 && !strcmp(name,"77"))return 9;
    if(dir==9 && !strcmp(name,"status"))return 10;
    if(!strcmp(name,"/proc/sys/kernel/sched_rt_period_us"))return 11;
    assert(!strcmp(name,"/proc/sys/kernel/sched_rt_runtime_us"));
    return 12;
}
static ssize_t mock_read(int fd,char *buf,size_t len) {
#if TEST_PROFILE_SF_SPLIT
    if(fd==16)return snprintf(buf,len,"org.gorevival.xr14.vulkan%s",wrong_app?"X":"")+1;
    if(fd==17)return snprintf(buf,len,"PrismWarp%s\n",bad_name?"X":"");
    if(fd==18 || fd==19)return snprintf(buf,len,"Name:\tx\nTgid:\t88\nPid:\t%d\n"
               "Uid:\t10023\t10023\t10023\t10023\n",fd==18?88:99+bad_tid);
#endif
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
#if TEST_PROFILE_SF_SPLIT
#define fstat(fd,st) mock_uid(st)
#define lstat mock_package
#define fdopendir mock_tasks
#define sched_getaffinity mock_getcpus
#define sched_setaffinity mock_setcpus
#define getpriority(where,pid) ((pid)==99?-10:nice_value)
#define sched_getscheduler(pid) ((pid)==99?(wrong_policy?SCHED_FIFO:SCHED_OTHER):mock_policy)
#define sched_getparam(pid,sp) ((sp)->sched_priority=(pid)==99?0:mock_priority,0)
#else
#define getpriority(where,pid) nice_value
#define sched_getscheduler(pid) mock_policy
#define sched_getparam(pid,sp) ((sp)->sched_priority=mock_priority,0)
#endif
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

#if TEST_PROFILE_SF_SPLIT
static void clean_case(void) {
    reset();
    duplicate=bad_name=wrong_app=wrong_uid=stale_app=bad_tid=wrong_policy=0;
    sets=refuse=sf_moved=warp_moved=0;
    sf_mask=warp_mask=15;
    assert(sf_find());
}
int main(void) {
    clean_case();
    assert(sf_enter(1) && sf_mask==3 && warp_mask==15 && mock_policy==SF_FIFO_POLICY);
    assert(sf_leave(1) && sf_mask==15 && warp_mask==15 && sets==2);
    assert(sf_enter(2) && sf_mask==3 && warp_mask==12 && mock_policy==SF_FIFO_POLICY);
    assert(sf_leave(2) && sf_mask==15 && warp_mask==15 && sets==6);
    assert(mock_policy==SCHED_OTHER && !mock_priority && calls==4);
    assert(sf_enter(3) && sf_leave(3) && sets==6 && calls==4);
    int *reject[]={&duplicate,&bad_name,&wrong_app,&wrong_uid,&stale_app,&bad_tid,&wrong_policy};
    for(unsigned i=0;i<sizeof reject/sizeof reject[0];++i) {
        clean_case(); *reject[i]=1;
        assert(!sf_enter(1) && !sets && !calls);
    }
    clean_case();warp_mask=7;assert(!sf_enter(1) && !sets);
    clean_case();sf_mask=31;assert(!sf_enter(1) && !sets);
    clean_case();denied=1;assert(!sf_enter(1) && sf_mask==15 && !sf_moved);
    clean_case();assert(sf_enter(1) && sf_leave(1));refuse=4;
    assert(!sf_enter(2) && sf_mask==15 && warp_mask==15 && !sf_moved && !warp_moved);
    clean_case();assert(sf_enter(1) && sf_leave(1));duplicate=1;
    assert(!sf_enter(2) && sets==2);
    clean_case();assert(sf_enter(1) && sf_leave(1) && sf_enter(2));refuse=5;
    assert(!sf_leave(2) && warp_moved && sf_mask==15 && mock_policy==SCHED_OTHER);
    sf_restore();assert(!warp_moved && warp_mask==15);
    clean_case();assert(sf_enter(1) && sf_leave(1) && sf_enter(2));warp_mask=4;
    assert(!sf_leave(2) && warp_mask==4 && sf_mask==15 && mock_policy==SCHED_OTHER);
    clean_case();assert(sf_enter(1) && sf_leave(1) && sf_enter(2));bad_tid=1;
    assert(!sf_leave(2) && warp_mask==12 && sf_mask==15 && mock_policy==SCHED_OTHER);
    return 0;
}
#else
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
#endif
