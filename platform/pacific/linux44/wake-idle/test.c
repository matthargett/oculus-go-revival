// SPDX-License-Identifier: GPL-2.0-only
// Exercise the real matching and state machine against a private fixture.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <assert.h>
#include <sched.h>
static int test_policy(pid_t tid) { return tid == 999 ? SCHED_FIFO : SCHED_OTHER; }
static int test_stat(int fd, struct stat *st) {
    char buf[16] = {0};
    int f = openat(fd,"owner",O_RDONLY);
    if (f < 0) return -1;
    int count = read(f,buf,sizeof(buf)-1);
    close(f);
    if (count <= 0) return -1;
    st->st_uid = atoi(buf);
    return 0;
}
static int fail_write;
static ssize_t test_write(int fd, const void *data, size_t len) {
    if (fail_write && --fail_write == 0) return -1;
    return write(fd,data,len);
}
#define write test_write
#define fstat test_stat
#define sched_getscheduler test_policy
#include "wake-idle.h"
#undef write
#undef fstat
#undef sched_getscheduler

static const char *const app = "org.chromium.chrome";
static const char *const gpu = "org.chromium.chrome:privileged_process0";
static const char *const sandbox = "org.chromium.chrome:sandboxed_process0:"
    "org.chromium.content.app.SandboxedProcessService0:101_1";
static const int pids[] = {101, 102, 102, 103, 103};
static const int tids[] = {501, 502, 503, 504, 505};
static const int uids[] = {10087, 10087, 10087, 90000, 90000};

static void put(int tid, const char *key, const char *value) {
    char path[96];
    snprintf(path,sizeof path,"%d/%s",tid,key);
    FILE *f = fopen(path,"w");
    assert(f && fputs(value,f) >= 0 && !fclose(f));
}
static void directory(int n) {
    char path[64];
    snprintf(path,sizeof path,"%d",n);
    if (mkdir(path,0700)) assert(errno==EEXIST);
}
static void create(int role, int tid) {
    char path[128],stat[256];
    const char *name = role == 0 ? app : role < 3 ? gpu : sandbox;
    int uid = uids[role], pid = pids[role];
    directory(pid);
    directory(tid);
    put(pid,"cmdline",name);
    snprintf(path,sizeof path,"%d/task",pid);
    if (mkdir(path,0700)) assert(errno==EEXIST);
    snprintf(path,sizeof path,"%d/task/%d",pid,tid);
    if (mkdir(path,0700)) assert(errno==EEXIST);
    snprintf(path,sizeof path,"task/%d/comm",tid);
    put(pid,path,wi_names[role]);
    put(tid,"cmdline",name);
    put(tid,"comm",wi_names[role]);
    snprintf(stat,sizeof stat,"Name:\t%s\nTgid:\t%d\nPid:\t%d\nUid:\t%d %d %d %d\n",
             wi_names[role],pid,tid,uid,uid,uid,uid);
    put(tid,"status",stat);
    snprintf(stat,sizeof stat,"%d",uid);
    put(tid,"owner",stat);
    put(tid,"schedstat","31 47 57\n");
    put(tid,"sched_wake_up_idle",role==1?"1\n":"0\n");
}
static void check(int active) {
    for (int i=0;i<WI_COUNT;i++) {
        char path[64];
        snprintf(path,sizeof path,"%d",tids[i]);
        int fd=open(path,O_RDONLY|O_DIRECTORY);
        assert(fd>=0 && wi_read(fd)==(active || i==1));
        close(fd);
    }
}
int main(void) {
    (void)wi_control;
    struct wi_state state = {0};
    assert(wi_role_for("org.chromium.chrome:privileged_process00","CrGpuMain")<0);
    assert(wi_role_for(app,"CrRendererMain")<0);
    assert(wi_role_for(sandbox,"CrRendererMain")==WI_RENDER);
    for (int i=0;i<WI_COUNT;i++) create(i,tids[i]);
    int out=open("test.log",O_WRONLY|O_CREAT|O_TRUNC,0600);
    assert(out>=0);
    wi_tick(&state,out,0,2,".");
    assert(state.active);
    check(0);
    wi_tick(&state,out,500,0,".");
    wi_tick(&state,out,1000,1,".");
    assert(state.active);
    check(1);
    wi_tick(&state,out,4000,1,".");
    wi_tick(&state,out,4100,0,".");
    check(0);
    fail_write=3;
    wi_tick(&state,out,5000,1,".");
    assert(state.finished && !state.active);
    check(0);
    wi_tick(&state,out,6000,0,".");
    put(tids[0],"owner","2000");
    wi_tick(&state,out,7000,1,".");
    assert(!state.active);
    check(0);
    create(0,tids[0]);
    wi_tick(&state,out,8000,1,".");
    check(1);
    // Renaming a synthetic directory simulates a numeric ID being reused.
    assert(!rename("504","old-504"));
    create(3,504);
    put(504,"sched_wake_up_idle","1\n");
    wi_tick(&state,out,113001,1,".");
    assert(!state.active && state.finished);
    int old=open("old-504",O_RDONLY|O_DIRECTORY),newfd=open("504",O_RDONLY|O_DIRECTORY);
    assert(wi_read(old)==0 && wi_read(newfd)==1);
    close(old);
    close(newfd);
    wi_tick(&state,out,114000,0,".");
    create(3,504);
    create(3,506);
    wi_tick(&state,out,115000,1,".");
    assert(!state.active);
    check(0);
    close(out);
    puts("wake-idle matching, no-write, rollback, timeout, identity and duplicate controls passed");
}
