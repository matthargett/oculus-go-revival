// SPDX-License-Identifier: GPL-2.0-only
// The storage-free lab accepts only pinned image data. Seal and verify local
// uploads. With the optional host reader, verify each chunk before use.
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <sched.h>
#include <linux/loop.h>
#include <linux/memfd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>

#define ROOT "/mnt/fw"
#define INPUT "/data/local/tmp/framework.sqfs"
static int logfd;
#if TEST_ACTIVITIES && TEST_TRIM_LOOP_CACHE
// Advice for loop0 only. Never target a nested APEX loop, the memfd or any disk.
#include <sys/statvfs.h>
#if TEST_HOST_FRAMEWORK
#include <linux/magic.h>
#include <sys/vfs.h>
#endif
static int cache_fd = -1;
static int open_cache(int image) {
    struct stat src,dev,mounted;
    struct statvfs fs;
    if (fstat(image,&src) || !S_ISREG(src.st_mode) || src.st_size!=FW_BYTES) return -1;
#if TEST_HOST_FRAMEWORK
    // Only the private, read-only, chunk-verified FUSE mount has this fd.
    // Keep the FUSE page cache warm. Advise only its duplicate loop layer.
    struct statfs host;
    int flags=fcntl(image,F_GETFL);
    if (flags<0 || (flags&O_ACCMODE)!=O_RDONLY || src.st_ino!=2 || src.st_uid ||
            (src.st_mode&07777)!=0400 || fstatfs(image,&host) ||
            host.f_type!=FUSE_SUPER_MAGIC || fstatvfs(image,&fs) || !(fs.f_flag&ST_RDONLY))
        return -1;
#else
    const int seals=F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_WRITE|F_SEAL_SEAL;
    if (fcntl(image,F_GET_SEALS)!=seals) return -1;
#endif
    int fd=open("/dev/block/loop0",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return -1;
    struct loop_info64 info={0};
    if (fd<3 || fstat(fd,&dev) || !S_ISBLK(dev.st_mode) ||
            ioctl(fd,LOOP_GET_STATUS64,&info) || info.lo_number || info.lo_offset ||
#if TEST_HOST_FRAMEWORK
            !(info.lo_flags&LO_FLAGS_READ_ONLY) ||
#endif
            stat(ROOT,&mounted) || mounted.st_dev!=dev.st_rdev ||
            statvfs(ROOT,&fs) || !(fs.f_flag&ST_RDONLY) || !(info.lo_flags&LO_FLAGS_AUTOCLEAR) ||
            info.lo_sizelimit!=FW_BYTES || info.lo_device!=src.st_dev || info.lo_inode!=src.st_ino) {
        close(fd);
        return -1;
    }
    return fd;
}
#endif
#define logmsg(...) dprintf(logfd, "<4>pacific-fw: " __VA_ARGS__)
#define check(x) do { if (!(x)) {int e=errno;logmsg("failed %s line=%d errno=%d\n",__FILE_NAME__,__LINE__,e);exit(1);} } while (0)
#if TEST_ACTIVITIES && TEST_PACIFIC_CPU
// RAM activity guest only. Honor any lower ceilings already set by the
// kernel. Use per-policy interactive tunables where this kernel exports them.
static int policy(int cpu,const char *key,const char *value) {
    char path[160];
    snprintf(path,sizeof(path),"/sys/devices/system/cpu/cpu%d/cpufreq/%s",cpu,key);
    int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    int result=-1;
    if(!strcmp(key,"scaling_max_freq")) {
        char before[32]={0};
        if(read(fd,before,sizeof(before)-1)<=0)goto done;
        if(atoi(before)<=atoi(value)){result=0;goto done;}
        if(lseek(fd,0,SEEK_SET)!=0)goto done;
    }
    result=write(fd,value,strlen(value))==(ssize_t)strlen(value)?0:-1;
done:
    close(fd);
    return result;
}
static void interactive(void) {
    for(int cpu=0;cpu<=2;cpu+=2) {
        int cap=policy(cpu,"scaling_max_freq",cpu?"1824000":"1593600");
        int mode=policy(cpu,"scaling_governor","interactive");
        int tune=-1;
        if(!mode) {
            tune=policy(cpu,"interactive/hispeed_freq",cpu?"1248000":"960000");
            tune|=policy(cpu,"interactive/go_hispeed_load","90");
            tune|=policy(cpu,"interactive/target_loads",cpu?"85 1500000:90 1800000:70 2100000:95":"80");
        }
        logmsg("cpu%d cap=%d interactive=%d tune=%d\n",cpu,cap,mode,tune);
    }
}
#endif
static void digest(int fd,size_t size,const char *expected) {
    void *library=dlopen("libcrypto.so",RTLD_NOW|RTLD_LOCAL);
    check(library);
    unsigned char *(*hash)(const void*,size_t,unsigned char*)=dlsym(library,"SHA256");
    check(hash);
    void *p=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);
    check(p!=MAP_FAILED);
    unsigned char bytes[32];
    char text[65];
    check(hash(p,size,bytes));
    for (int i=0;i<32;i++) snprintf(text+2*i,3,"%02x",bytes[i]);
    check(!strcmp(text,expected));
    munmap(p,size);
    dlclose(library);
}
static int stage(const char *path, unsigned size, const char *expected) {
    int source=-1;
    for (int i=0;i<400;i++) {
        struct stat st;
        if (!lstat(path,&st) && S_ISREG(st.st_mode) && st.st_size==size) {
            source=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
            break;
        }
        usleep(200000);
    }
    check(source>=0);
    struct stat st;
    check(!fstat(source,&st) && S_ISREG(st.st_mode) && st.st_uid==2000 && st.st_size==size);
    int copy=syscall(SYS_memfd_create,"fw",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    check(copy>=0);
    static char buf[262144];
    for (size_t left=size;left;) {
        ssize_t got=read(source,buf,left>sizeof(buf) ? sizeof(buf) : left);
        check(got>0);
        check(write(copy,buf,got)==got);
        left-=got;
    }
    close(source);
    check(fcntl(copy,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_WRITE|F_SEAL_SEAL)==0);
    digest(copy,size,expected);
    logmsg("sealed and checked %u bytes\n",size);
    return copy;
}
static void mount_loop(int fd, const char *where, const char *type, int id, off_t off, uint64_t bytes) {
    char node[64];
    snprintf(node,sizeof(node),"/dev/block/loop%d",id);
    if (access(node,F_OK)) {
        int control=open("/dev/loop-control",O_RDWR|O_CLOEXEC);
        check(control>=0);
        check(ioctl(control,LOOP_CTL_ADD,id)==id || errno==EEXIST);
        close(control);
        for (int i=0;i<200 && access(node,F_OK);i++) usleep(5000);
    }
    int loop=open(node,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    check(loop>=0);
    struct loop_info64 info={.lo_flags=LO_FLAGS_READ_ONLY|LO_FLAGS_AUTOCLEAR,
                             .lo_offset=off,.lo_sizelimit=bytes};
    check(ioctl(loop,LOOP_SET_FD,fd)==0);
    if (ioctl(loop,LOOP_SET_STATUS64,&info)) {
        ioctl(loop,LOOP_CLR_FD,0);
        check(0);
    }
    if (mount(node,where,type,MS_NODEV|MS_NOSUID|MS_RDONLY,off?"noload":NULL)) {
        logmsg("mount %s errno=%d\n",where,errno);
        exit(1);
    }
    close(loop);
}

static void apex(void) {
    check(!mount("tmpfs",ROOT "/apex","tmpfs",MS_NOSUID|MS_NODEV,"size=4m"));
    DIR *d=opendir(ROOT "/system/apex");
    check(d);
    struct dirent *ent;
    int n=0;
    while ((ent=readdir(d))) {
        char name[160],file[256],dest[256];
        size_t len=strlen(ent->d_name);
        if (len<6 || strcmp(ent->d_name+len-5,".apex")) continue;
        check(len<sizeof(name) && !strncmp(ent->d_name,"com.android.",12));
        memcpy(name,ent->d_name,len-5);
        name[len-5]=0;
        snprintf(file,sizeof(file),ROOT "/system/apex/%s.apex",name);
        snprintf(dest,sizeof(dest),ROOT "/apex/%s",name);
        int fd=open(file,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
        check(fd>=0);
        // Pinned March image. First ZIP member is uncompressed,
        // starts at 4096 and contains an ext4 superblock.
        unsigned char head[64];
        uint16_t magic;
        check(read(fd,head,sizeof(head))==sizeof(head));
        check(!memcmp(head,"PK\003\004",4) && head[8]==0 && head[9]==0 &&
              !memcmp(head+30,"apex_payload.img",16));
        uint32_t bytes;
        memcpy(&bytes,head+18,sizeof(bytes));
        struct stat st;
        check(!fstat(fd,&st) && bytes>=4096 && (uint64_t)bytes+4096<=(uint64_t)st.st_size);
        check(pread(fd,&magic,2,4096+1024+56)==2 && magic==0xef53);
        check(!mkdir(dest,0755));
        logmsg("mounting %s on loop%d\n",name,n+1);
        mount_loop(fd,dest,"ext4",++n,4096,bytes);
        close(fd);
    }
    closedir(d);
    logmsg("mounted %d read-only APEX payloads\n",n);
    check(n==FW_APEXES);
}
#if TEST_ACTIVITIES && TEST_PACIFIC_CPU && TEST_SOFTWARE_AUDIO
#include "warp-access.h"
#endif
static void bind_root(const char *path) {
    char to[90];
    snprintf(to,sizeof(to),ROOT "%s",path);
    check(!mount(path,to,NULL,MS_BIND,0));
}

#if ALLOCATOR
#include "framework-allocator.h"
#if TEST_SOFTWARE_AUDIO
#include "framework-sound.h"
#endif
#if TEST_ZYGOTE
#include "framework-zygote.h"
#endif
#endif
#if TEST_DISPLAY_PROFILE
#include "framework-trace.h"
#endif
#if TEST_PAD_SIM
#include "framework-pads.h"
#endif
// A private view of the verified framework and RAM-only Android partitions.
// No helper executes shell-controlled input until all privileges are dropped.
static void run_app_checks(void) {
#if ALLOCATOR
    vendor_root();
#if TEST_SOFTWARE_AUDIO
    sound_mount();
#if TEST_ACTIVITIES
    // The verified software HAL image has just vintf/ under odm/etc.
    // Retain that subtree while adding the framework widget declaration.
    int vintf=open(ROOT "/odm/etc/vintf",O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    check(vintf>=0);
    char path[48];
    snprintf(path,sizeof(path),"/proc/self/fd/%d",vintf);
    check(!mount("/framework-ld/activity-etc",ROOT "/odm/etc",NULL,MS_BIND,0));
    check(!mount(path,ROOT "/odm/etc/vintf",NULL,MS_BIND,0));
    close(vintf);
#endif
#if TEST_SOFTWARE_KEYMINT
    // Supply the merged audio and KeyMint manifest before service discovery.
    check(!mount("/framework-ld/keymint.xml", ROOT "/odm/etc/vintf/manifest.xml", NULL, MS_BIND, 0));
#endif
#endif
#else
    bind_root("/dev");
#endif
    bind_root("/proc");
    bind_root("/sys");
    // libselinux in the system service manager reads the nested status mount.
    bind_root("/sys/fs/selinux");
#if TEST_SERVICES
    // Android recovery init already generated the cgroup map.
    check(!access("/dev/cgroup_info/cgroup.rc",R_OK));
    check(!mkdir(ROOT "/dev/cgroup_info",0755));
    bind_root("/dev/cgroup_info");
    check(!mount(NULL,ROOT "/dev/cgroup_info",NULL,MS_REMOUNT|MS_BIND|MS_RDONLY|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
    bind_root("/sys/fs/cgroup");
#if TEST_ACTIVITIES
    // Zygote must be able to create and populate per-UID process groups.
    struct statfs cgv2;
    check(!statfs(ROOT "/sys/fs/cgroup",&cgv2) && (unsigned long)cgv2.f_type==0x63677270UL);
    check(!mount(NULL,ROOT "/sys/fs/cgroup",NULL,MS_REMOUNT|MS_BIND|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
    // PACIFIC_CGROUP_OWNER: libprocessgroup inherits UID/GID and directory
    // mode from this mount. App-zygote children are grouped by system_server.
    // Apply before zygote starts. Preserve the rest of read-only sysfs.
    const char *cg = ROOT "/sys/fs/cgroup";
    const char *cgprocs = ROOT "/sys/fs/cgroup/cgroup.procs";
    struct stat group_stat;
    check(!stat(cg,&group_stat) && S_ISDIR(group_stat.st_mode));
    check(!chown(cg,1000,1000) && !chmod(cg,0775));
    check(!chown(cgprocs,1000,1000) && !chmod(cgprocs,0664));
    check(!stat(cg,&group_stat) && group_stat.st_uid==1000 &&
          group_stat.st_gid==1000 && (group_stat.st_mode&0777)==0775);
    logmsg("cgroup2 process group root delegated to Android system\n");

#else
    check(!mount(NULL,ROOT "/sys/fs/cgroup",NULL,MS_REMOUNT|MS_BIND|MS_RDONLY|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
#endif
#endif
#if ALLOCATOR
#if TEST_ACTIVITIES && TEST_PACIFIC_CPU && TEST_SOFTWARE_AUDIO
    warp_mount();
#endif
    check(!mount(NULL,ROOT "/sys",NULL,MS_REMOUNT|MS_BIND|MS_RDONLY|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
#endif
    bind_root("/data");
#if TEST_MONADO
    check(!mkdir(ROOT "/data/pacific-openxr",0755));
    check(!mount("/framework-ld/pacific-openxr",ROOT "/data/pacific-openxr",NULL,MS_BIND,0));
    check(!mount(NULL,ROOT "/data/pacific-openxr",NULL,MS_REMOUNT|MS_BIND|MS_RDONLY|MS_NODEV|MS_NOSUID,NULL));
#endif
    check(!mount("/framework-ld",ROOT "/linkerconfig",NULL,MS_BIND,0));
    check(!mkdir("/data/system",0755) || errno==EEXIST);
    check(!mkdir("/data/system/environ",0700));
    check(!chown("/data/system/environ",2000,2000));
    check(!mkdir("/data/dalvik-cache",0755) || errno==EEXIST);
    check(!mkdir("/data/dalvik-cache/arm64",0700) || errno==EEXIST);
    check(!chown("/data/dalvik-cache/arm64",2000,2000));
    check(!chdir(ROOT));
#if TEST_ZYGOTE
    // Present canonical /apex paths to the Zygote descriptor check.
    // A plain chroot still exposes /mnt/fw/apex through procfs on 4.4.
    check(!mount(".","/",NULL,MS_MOVE,NULL));
#endif
    check(!chroot(".") && !chdir("/"));
#if TEST_PAD_SIM
    // Lab only (PADS.md). Before the first guest process, and long before
    // this process gives up root.
    pads_start();
#endif
#if TEST_DISPLAY_PROFILE
    start_profile();
#endif
    // Recovery's context manager rejects the system Binder header.
    // Only the verified manager runs as system, before any shell input.
    pid_t manager=fork();
    check(manager>=0);
    if (!manager) {
        if (setgroups(0,NULL) || setgid(1000) || setuid(1000) ||
            prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(6);
        clearenv();
        setenv("ANDROID_ROOT","/system",1);
        for (int i=3;i<1024;i++) close(i);
        execl("/system/bin/servicemanager","servicemanager",(char*)NULL);
        _exit(127);
    }
    usleep(400000);
    int result=0;
    if (waitpid(manager,&result,WNOHANG)) {
        logmsg("system servicemanager exited status=%d\n",result);
    } else {
        logmsg("system servicemanager pid=%d\n",manager);
    }
#if ALLOCATOR
    start_hal("/system/bin/hwservicemanager",1000);
    start_hal("/vendor/bin/hw/android.hardware.graphics.allocator@2.0-service",1000);
#endif
#if TEST_ZYGOTE
    launch_zygote();
#endif
    check(!setgroups(0,NULL) && !setgid(2000) && !setuid(2000));
    check(!prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL));
    if (getuid()!=2000 || getgid()!=2000) _exit(2);
    close(logfd);
    logfd=-1;
    clearenv();
    setenv("PATH","/system/bin",1);
    setenv("ANDROID_ROOT","/system",1);
    setenv("ANDROID_DATA","/data",1);
    setenv("TMPDIR","/data/local/tmp",1);
#if TEST_ACTIVITIES
    const int requests=18,wait_ticks=800;
#else
    const int requests=8,wait_ticks=450;
#endif
    for (int n=1;n<=requests;n++) {
        char req[100],out[100];
        snprintf(req,sizeof(req),"/data/local/tmp/launch-%d",n);
        snprintf(out,sizeof(out),"/data/local/tmp/log-%d",n);
        for (int tick=0;tick<wait_ticks && access(req,F_OK);tick++) usleep(200000);
        if (access(req,F_OK)) return;
        int fd=open(out,O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL,0600);
        if(fd<0) _exit(3);
#if TEST_ACTIVITIES && TEST_TRIM_LOOP_CACHE
        // The first request follows guest startup. No shell has executed.
        if(n==1) {
            int status=-1;
            if(cache_fd>=0) {
                status=posix_fadvise(cache_fd,0,FW_BYTES,POSIX_FADV_DONTNEED);
                close(cache_fd);
                cache_fd=-1;
            }
            dprintf(fd,"loop0 fadvise=%d\n",status);
        }
#endif
        pid_t p=fork();
        if (!p) {
            int in=open("/dev/null",O_RDONLY|O_CLOEXEC);
            if (in<0 || dup2(in,0)<0 || dup2(fd,1)<0 || dup2(fd,2)<0) _exit(4);
            for (int i=3;i<1024;i++) close(i);
            execl("/system/bin/sh","sh","/data/local/tmp/apptest/run",(char*)NULL);
            dprintf(2,"exec sh errno=%d\n",errno);
            _exit(127);
        }
        int st=0;
        if (p<=0 || waitpid(p,&st,0)!=p) _exit(5);
        dprintf(fd,"finished exit=%d signal=%d\n",WIFEXITED(st)?WEXITSTATUS(st):-1,
                WIFSIGNALED(st)?WTERMSIG(st):0);
        close(fd);
    }
}

#if TEST_HOST_FRAMEWORK
#include "framework-host.h"
#endif
#if TEST_PACIFIC_FENCES
#include "framework-fences.h"
#endif

#if TEST_VENUS_NODE
#define PACIFIC_VENUS_NODE_ONLY
#define report(fmt,...) logmsg(fmt "\n",__VA_ARGS__)
#include "probe-venus.h"
#undef report
#endif
#if TEST_ACTIVITIES && TEST_PACIFIC_CPU && TEST_KGSL_MIN
#include "kgsl-min.h"
#endif

int main(int argc,char **argv) {
#if TEST_ZYGOTE
    if (argc==2 && !strcmp(argv[1],"--idmap2d")) return idmap_request();
#else
    (void)argv;
#endif
    if (argc!=1) return 2;
    logfd=open("/dev/kmsg",O_WRONLY|O_CLOEXEC);
    if (getuid() || logfd<0) return 1;
#if TEST_VENUS_NODE
    // Recovery-shell only. This node is absent from the app device namespace.
    int vrc=venus_device();
    if (!vrc && (lchown(VENUS_NODE,2000,2000) || chmod(VENUS_NODE,0600))) vrc=-errno;
    logmsg("venus shell node rc=%d\n",vrc);
#endif
#if TEST_ACTIVITIES && TEST_PACIFIC_CPU
#if TEST_SOFTWARE_AUDIO
    warp_delegate();
#endif
    interactive();
#if TEST_KGSL_MIN
    pacific_gpu_trial();
#endif
#endif
#if TEST_PACIFIC_FENCES
    pulse();
#endif
    logmsg("waiting for image\n");
#if TEST_ZYGOTE
    // Keep all mount changes private to the framework and its children.
#if TEST_DISPLAY_PROFILE
    prepare_profile();
#endif
    check(!unshare(CLONE_NEWNS));
    check(!mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL));
#endif
#if TEST_HOST_FRAMEWORK
    int src=host_stage();
#else
    int src=stage(INPUT,FW_BYTES,FW_HASH);
#endif
    check(!mkdir(ROOT,0755));
    mount_loop(src,ROOT,"squashfs",0,0,FW_BYTES);
#if TEST_ACTIVITIES && TEST_TRIM_LOOP_CACHE
    cache_fd=open_cache(src);
#endif
    close(src);
    logmsg("squashfs ready\n");
    apex();
    check(!access(ROOT "/apex/com.android.runtime/bin/linker64",X_OK));
    logmsg("ready\n");
    if (FW_APEXES>1) run_app_checks();
    return 0;
}
