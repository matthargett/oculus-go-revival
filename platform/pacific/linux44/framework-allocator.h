// SPDX-License-Identifier: GPL-2.0-only
// Only trusted recovery and signed framework files can reach this code.
static void vendor_root(void) {
    int fd=stage("/data/local/tmp/display.sqfs",11538432,
                 "7dc1f7bc792bfb8b2eb6a483bbf57b1394299611aa218ae0136c89a1824d457c");
    check(fd>=0);
    check(!mkdir("/mnt/graphics",0755));
    mount_loop(fd,"/mnt/graphics","squashfs",33,0,11538432);
    close(fd);
    check(!mount("/mnt/graphics/vendor",ROOT "/vendor",NULL,MS_BIND,0));
    // A fresh tmpfs gives the guest only the devices it needs. No raw
    // partitions, input, video, panel, kmsg or unrelated device nodes.
    check(!mount("tmpfs",ROOT "/dev","tmpfs",MS_NOSUID,"size=2m,mode=0755"));
    const char* nodes[]={"null","zero","urandom","random","binder","hwbinder",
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
    check(!mkdir(ROOT "/dev/__properties__",0755));
    bind_root("/dev/__properties__");
    check(!symlink("/proc/self/fd/0",ROOT "/dev/stdin"));
    check(!symlink("/proc/self/fd/1",ROOT "/dev/stdout"));
    check(!symlink("/proc/self/fd/2",ROOT "/dev/stderr"));
    check(!chown("/dev/ion",2000,1003) && !chmod("/dev/ion",0660));
    check(!chown("/dev/kgsl-3d0",2000,1003) && !chmod("/dev/kgsl-3d0",0660));
    check(!chown("/dev/ashmem",2000,1003) && !chmod("/dev/ashmem",0660));
}
static void start_hal(const char *bin,int uid) {
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        gid_t group=1003;
        if (setgroups(uid==1000?1:0,&group) || setgid(uid) || setuid(uid) ||
            prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(6);
        clearenv();
        setenv("ANDROID_ROOT","/system",1);
        setenv("ANDROID_DATA","/data",1);
        setenv("ASEC_MOUNTPOINT","/mnt/asec",1);
        for (int i=3;i<1024;i++) close(i);
        execl(bin,bin,(char*)NULL);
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
