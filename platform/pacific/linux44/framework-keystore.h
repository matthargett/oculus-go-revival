// SPDX-License-Identifier: GPL-2.0-only
#include <linux/magic.h>
// Guest software keystore with no physical key hardware.
static void key_service(const char *bin, const char *path, int uid) {
    struct statfs fs;
    struct stat st;
    check(!statfs("/data/misc",&fs) && fs.f_type==TMPFS_MAGIC);
    const char *absent[]={"/dev/qseecom","/dev/block/mmcblk0","/dev/block/sda",NULL};
    for (int i=0;absent[i];i++) check(lstat(absent[i],&st)<0 && errno==ENOENT);
    private_dir(path,0700,uid,uid);
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        android_env();
        check(!setgroups(0,NULL) && !setgid(uid) && !setuid(uid));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        int in=open("/dev/null",O_RDONLY|O_CLOEXEC);
        if (in<0 || dup2(in,0)<0) _exit(7);
        for (int i=3;i<1024;i++) close(i);
        execl(bin,bin,path,(char*)NULL);
        _exit(127);
    }
    logmsg("%s pid=%d\n",bin,p);
}
