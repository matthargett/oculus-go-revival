// SPDX-License-Identifier: GPL-2.0-only
// Only trusted recovery and signed framework files can reach this code.
#if TEST_IMU_READER
#include "framework-imu.h"
#endif
static void vendor_root(void) {
#if TEST_MAPPER_CUBE_PROBE && TEST_BRESENHAM
    const int bytes=11808768;
    const char *hash="a6adac249766d041f06fb036dede5b8da51ed27c3a99af0c10f6fabcd64119e7";
#elif TEST_BRESENHAM
    const int bytes=11808768;
    const char *hash="2e922b2417901aafe72b0c89208d1c2c7787cb0508b6e449391c1043b2425d68";
#elif TEST_MAPPER_CUBE_PROBE && TEST_PROVOKING_VERTEX
    const int bytes=11804672;
    const char *hash="082be7339221a6375c8b1d8e343a8d6e852ba13612b93d4752dae0e40667e2a4";
#elif TEST_FORMAT_LISTS && TEST_PROVOKING_VERTEX
    const int bytes=11804672;
    const char *hash="b30484bd300d1b3080a7da67911c95c6cde04afcee2ad23d8d95e6bd4741d278";
#elif TEST_MAPPER_CUBE_PROBE
    const int bytes=11804672;
    const char *hash="eaec520a77c220a7533f37c2b988f57d735d16e0f22c6ea9a7f2b8ad99c7d9df";
#elif TEST_FORMAT_LISTS
    const int bytes=11804672;
    const char *hash="fec7838d665cd478aad02fbcd2da2f8232d44e0d522e141a85c4e4f015551a56";
#elif TEST_SDM_EXTENSION
    const int bytes=11763712;
    const char *hash="4cd09a91c74917d743c53b5df7d0cd7df6e5a6db82bf5d024e65175b37146269";
#elif TEST_HEALTH
    const int bytes=11669504;
    const char *hash="875c17d4b6e8666fa495631fdab74a72e53dc0a2991e1933fa3902983021f536";
#elif TEST_COMPOSER
    const int bytes=11563008;
    const char *hash="179d4e0c78c5f87a4eb92c41144814f678eaeda1b18dad07e7e65c2feef8aa24";
#else
    const int bytes=11538432;
    const char *hash="7dc1f7bc792bfb8b2eb6a483bbf57b1394299611aa218ae0136c89a1824d457c";
#endif
    int fd=stage("/data/local/tmp/display.sqfs",bytes,hash);
    check(fd>=0);
    check(!mkdir("/mnt/graphics",0755));
    mount_loop(fd,"/mnt/graphics","squashfs",33,0,bytes);
    close(fd);
    check(!mount("/mnt/graphics/vendor",ROOT "/vendor",NULL,MS_BIND,0));
    // A fresh tmpfs gives the guest only the devices it needs. No raw
    // partitions, input, video, kmsg or unrelated device nodes.
    check(!mount("tmpfs",ROOT "/dev","tmpfs",MS_NOSUID,"size=2m,mode=0755"));
#if TEST_COMPOSER
    // Never share display ownership with a shell framebuffer test.
    check(!mkdir(ROOT "/dev/graphics",0755) && !chmod(ROOT "/dev/graphics",0755));
    check(!chown("/dev/graphics/fb0",1000,1003) && !chmod("/dev/graphics/fb0",0660));
#endif
    const char* nodes[]={
#if TEST_COMPOSER
                         "graphics/fb0","vndbinder",
#endif
                         "null","zero","urandom","random","binder","hwbinder",
                         "ashmem","ion","kgsl-3d0","socket/property_service",NULL};
    check(!mkdir(ROOT "/dev/socket",0755));
    check(!chmod(ROOT "/dev/socket",0755));
    for(int i=0; nodes[i]; ++i) {
        char from[80],to[120];
        snprintf(from,sizeof(from),"/dev/%s",nodes[i]);
        snprintf(to,sizeof(to),ROOT "%s",from);
        int out=open(to,O_WRONLY|O_EXCL|O_CLOEXEC|O_CREAT,0600);
        check(out>=0);
        close(out);
        check(!mount(from,to,NULL,MS_BIND,0));
    }
#if TEST_IMU_READER
    mount_imu_pair();
#endif
    check(!mkdir(ROOT "/dev/__properties__",0755));
    bind_root("/dev/__properties__");
    check(!symlink("/proc/self/fd/0",ROOT "/dev/stdin"));
    check(!symlink("/proc/self/fd/1",ROOT "/dev/stdout"));
    check(!symlink("/proc/self/fd/2",ROOT "/dev/stderr"));
    // App UIDs are outside AID_GRAPHICS. Only these three accelerator
    // nodes use the app profile mode. Never expose the panel framebuffer.
    const int app_mode=TEST_ACTIVITIES ? 0666 : 0660;
    check(!chown("/dev/ion",2000,1003) && !chmod("/dev/ion",app_mode));
    check(!chown("/dev/kgsl-3d0",2000,1003) && !chmod("/dev/kgsl-3d0",app_mode));
    check(!chown("/dev/ashmem",2000,1003) && !chmod("/dev/ashmem",app_mode));
}
#if TEST_COMPOSER && TEST_ACTIVITIES
#include <linux/magic.h>
#include <sys/resource.h>
#include <sys/vfs.h>
static int composer_sysfs_node(const char *path) {
    struct stat st;
    struct statfs fs;
    return !lstat(path,&st) && S_ISREG(st.st_mode) && st.st_uid==0 &&
           !statfs(path,&fs) && fs.f_type==SYSFS_MAGIC;
}
static void composer_bind_control(const char *path) {
    check(!mount(path,path,NULL,MS_BIND,NULL));
    check(!mount(NULL,path,NULL,MS_BIND|MS_REMOUNT|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL));
    check(!chown(path,0,1003) && !chmod(path,0664));
}
#if TEST_COMPOSER_DFPS
// dynamic_fps can read as EOF until power-on. Check the same panel limits
// used by mdss_mdp_dfps_update_params, excluding the experimental 90 Hz DT.
static int composer_panel_range(void) {
    const char *path="/sys/devices/virtual/graphics/fb0/msm_fb_panel_info";
    if (!composer_sysfs_node(path)) return 0;
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return 0;
    char buf[4096];
    ssize_t n=read(fd,buf,sizeof(buf)-1);
    close(fd);
    if (n<=0) return 0;
    buf[n]=0;
    return strstr(buf,"\ndyn_fps_en=1\nmin_fps=60\nmax_fps=72\n")!=NULL;
}
#endif
// SDM sets idle_time on every frame. Keep /sys read-only in the parent and
// grant writable bind mounts exclusively to the composer child.
static void composer_controls(void) {
    const char *idle="/sys/devices/virtual/graphics/fb0/idle_time";
    if (!composer_sysfs_node(idle)) return;
    check(!unshare(CLONE_NEWNS));
    check(!mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL));
    composer_bind_control(idle);
#if TEST_COMPOSER_DFPS
    const char *fps="/sys/devices/virtual/graphics/fb0/dynamic_fps";
    if (composer_sysfs_node(fps) && composer_panel_range()) {
        composer_bind_control(fps);
        logmsg("composer dynamic_fps enabled range=60-72\n");
    } else {
        logmsg("composer dynamic_fps denied: node or panel range\n");
    }
#endif
}
#endif
static void start_hal(const char *bin,int uid) {
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        gid_t groups[]={1003,3009,1026};
        int vendor_manager=!strcmp(bin,"/vendor/bin/vndservicemanager");
        int compositor=!strcmp(bin,"/system/bin/surfaceflinger") ||
                       !strcmp(bin,"/vendor/bin/hw/android.hardware.graphics.composer@2.1-service");
#if TEST_COMPOSER && TEST_ACTIVITIES
#if TEST_DISPLAY_NICE
        // Only these children start with higher CFS priority. Keep the
        // system UID transition, no-new-privileges and RT budget intact.
        if(compositor && uid==1000)
            check(!setpriority(PRIO_PROCESS,0,-10));
#endif
#if TEST_DISPLAY_RTPRIO
        // Let these two services request low FIFO priorities themselves.
        // Do not grant CAP_SYS_NICE or change the kernel RT budget.
        if(compositor && uid==1000) {
            const struct rlimit rt={2,2};
            check(!setrlimit(RLIMIT_RTPRIO,&rt));
        }
#endif
        if(!strcmp(bin,"/vendor/bin/hw/android.hardware.graphics.composer@2.1-service"))
            composer_controls();
#endif
        int n=uid!=1000?0:(vendor_manager?2:(compositor?3:1));
        if (!strcmp(bin,"/vendor/bin/hw/android.hardware.health@2.0-service.marlin")) n=0;
#if TEST_RAM_VOLD
        if (!strcmp(bin,"/linkerconfig/ram-vold")) n=0;
#endif
#if TEST_IMU_READER
        const int motion=!strcmp(bin,IMU_READER);
        if (motion) n=0;
#endif
        if (setgroups(n,groups) || setgid(uid) || setuid(uid) ||
            prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(6);
        // artd needs the four signed, SDK-filtered classpaths prepared
        // before Zygote starts. All other services get a clean environment.
        if (uid!=1082) clearenv();
        setenv("ANDROID_ROOT","/system",1);
        setenv("ANDROID_DATA","/data",1);
        setenv("ASEC_MOUNTPOINT","/mnt/asec",1);
        for (int i=3;i<1024;i++) close(i);
#if TEST_IMU_READER
        if (motion) {
            execl(bin,bin,TEST_IMU_CALIBRATE ? "--calibrate" : "--observe",(char*)NULL);
            _exit(127);
        }
#endif
        if (vendor_manager) execl(bin,bin,"/dev/vndbinder",(char*)NULL);
        else execl(bin,bin,(char*)NULL);
        _exit(127);
    }
    usleep(800000);
    int result=0;
    if (waitpid(p,&result,WNOHANG)) {
        logmsg("%s exited status=%d\n",bin,result);
    } else {
        logmsg("%s pid=%d\n",bin,p);
    }
}
