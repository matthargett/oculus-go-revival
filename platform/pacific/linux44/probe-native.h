// SPDX-License-Identifier: GPL-2.0-only
// One short-lived Android ELF in an otherwise static RAM system.
#pragma once
#include <grp.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

static int native_node(const char *device,const char *devfile)
{
    unsigned maj=0,min=0;
    FILE *sys=fopen(devfile,"r");
    if (!sys) return -1;
    int n=fscanf(sys,"%u:%u",&maj,&min);
    fclose(sys);
    if (n!=2 || !maj || maj>4095 || min>1048575) return -1;
    dev_t dev=makedev(maj,min);
    struct stat st;
    if (mknod(device,S_IFCHR|0600,dev) && errno!=EEXIST) return -1;
    if (lstat(device,&st) || !S_ISCHR(st.st_mode) || st.st_rdev!=dev ||
        chown(device,2000,2000) || chmod(device,0600)) return -1;
    return 0;
}

static void native_start(int output, pid_t parent)
{
    int input=open("/dev/null",O_RDONLY);
    if (input<0 || dup2(input,0)<0 || dup2(output,1)<0 || dup2(output,2)<0) _exit(120);
    close(input);
    close(output);
    if (setgroups(0,NULL) || setgid(2000) || setuid(2000) || getuid()!=2000 ||
        prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL) ||
        prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent) _exit(121);
    char *const argv[]={"/system/bin/probe",NULL};
    char *const env[]={"ANDROID_ROOT=/system","ANDROID_DATA=/tmp","TMPDIR=/tmp",
        "LD_LIBRARY_PATH=/system/lib64:/system/vendor/lib64:/system/vendor/lib64/egl",NULL};
    execve(argv[0],argv,env);
    dprintf(2,"exec errno=%d\n",errno);
    _exit(122);
}

static void probe_native(void)
{
    if (native_node("/dev/kgsl-3d0","/sys/class/kgsl/kgsl-3d0/dev")) {
        report("native KGSL unavailable"); _exit(1);
    }
    int ion=native_node("/dev/ion","/sys/class/misc/ion/dev");
    int ashmem=native_node("/dev/ashmem","/sys/class/misc/ashmem/dev");
    report("native starting uid=2000 ion=%d ashmem=%d",ion,ashmem);
    int stream[2];
    if (pipe2(stream,O_CLOEXEC)) _exit(2);
    pid_t parent=getpid(), child=fork();
    if (child<0) _exit(3);
    if (!child) { close(stream[0]); native_start(stream[1],parent); }
    close(stream[1]);
    char buf[256], line[368];
    size_t used=0;
    int lines=0;
    for (;;) {
        ssize_t n=read(stream[0],buf,sizeof(buf));
        if (n<0 && errno==EINTR) continue;
        if (n<=0) break;
        for (int i=0;i<n;i++) {
            if (buf[i]!='\n' && buf[i]!='\r') line[used++]=buf[i]?buf[i]:' ';
            if (used && (used==sizeof(line)-1 || buf[i]=='\n' || buf[i]=='\r')) {
                line[used]=0;
                if (lines++<128) report("native %s",line);
                used=0;
            }
        }
    }
    close(stream[0]);
    if (used && lines<128) {line[used]=0;report("native %s",line);}
    int status=-1;
    if (waitpid(child,&status,0)!=child) _exit(4);
    report("native exit=%d signal=%d",WIFEXITED(status)?WEXITSTATUS(status):-1,
           WIFSIGNALED(status)?WTERMSIG(status):0);
    if (status) _exit(5);
}
