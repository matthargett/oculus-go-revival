// SPDX-License-Identifier: GPL-2.0-only
// Only for the disposable Android 14 RAM lab. Keep the rest of guest sysfs read-only.
#include <limits.h>
#include <sys/utsname.h>
#define WARP_NODE "/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline"
#define WARP_PACKAGE "org.freedesktop.monado.openxr_runtime"
static uid_t warp_service_uid(void) {
    struct stat st;
    int fd=open("/data/system/packages.list",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return 0;
    if (fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_uid!=1000 || (st.st_mode&0002)) {
        close(fd);
        return 0;
    }
    FILE *list=fdopen(fd,"r");
    if (!list) {close(fd);return 0;}
    char line[4096],pkg[256],token[7];
    uid_t uid=0;
    while (fgets(line,sizeof line,list)) {
        if (!strchr(line,'\n')) {uid=0;break;}
        int fields=sscanf(line,"%255s %6s",pkg,token);
        if (fields<1 || strcmp(pkg,WARP_PACKAGE)) continue;
        // Only a unique secondary field in 10000..19999 is valid. Read one
        // extra character so suffixes, signs and overflowing numbers fail.
        if (uid || fields!=2 || token[0]!='1' || strlen(token)!=5 ||
            strspn(token,"0123456789")!=5) {uid=0;break;}
        uid=(uid_t)strtoul(token,NULL,10);
    }
    if (ferror(list)) uid=0;
    fclose(list);
    return uid;
}
static void warp_delegate(void) {
    struct utsname name;
    struct stat st;
    if (getuid() || uname(&name) || strcmp(name.release,"4.4.302-pacific") ||
        !access("/dev/block/bootdevice",F_OK) || errno!=ENOENT ||
        lstat(WARP_NODE,&st) || !S_ISREG(st.st_mode) || st.st_uid ||
        (st.st_mode&0777)!=0644 || fork()!=0) return;
    for (int i=0;i<900;i++) {
        uid_t uid=warp_service_uid();
        if (uid) {
            int rc=lchown(WARP_NODE,uid,0);
            logmsg("warp delegate uid=%u result=%d\n",uid,rc?-errno:0);
            _exit(rc!=0);
        }
        usleep(250000);
    }
    logmsg("warp delegate timed out\n");
    _exit(1);
}
static void warp_mount(void) {
    char path[PATH_MAX],dest[PATH_MAX+sizeof ROOT];
    struct stat a,b;
    if (!realpath(WARP_NODE,path) || strncmp(path,"/sys/devices/",13)) return;
    snprintf(dest,sizeof dest,ROOT "%s",path);
    if (lstat(path,&a) || !S_ISREG(a.st_mode) || lstat(dest,&b) ||
        a.st_dev!=b.st_dev || a.st_ino!=b.st_ino || mount(path,dest,NULL,MS_BIND,NULL)) {
        logmsg("warp mount failed %d\n",errno);
        return;
    }
    if (mount(NULL,dest,NULL,MS_REMOUNT|MS_BIND|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL)) {
        logmsg("warp remount failed %d\n",errno);
        check(!umount(dest));
    } else logmsg("warp guest node %s\n",path);
}
#undef WARP_NODE
#undef WARP_PACKAGE
