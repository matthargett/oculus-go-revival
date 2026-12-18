// SPDX-License-Identifier: GPL-2.0-only
// Included after inherited_socket(), android_env() and private_dir().
// Both executables come from the sealed, read-only framework image.
#pragma once
#include <linux/capability.h>
#include <linux/magic.h>
#include <linux/securebits.h>
#include <sys/resource.h>

// Android 14's lmkd selects the in-kernel path using access(minfree,W_OK).
// Pacific 4.4 has this driver, without PSI or MEMCG. Follow init.rc on
// just these two knobs in the daemon's own mount namespace. Parameter values
// and inode ownership are kernel-wide until this temporary boot ends.
static void memory_lmk_parameters(void) {
    const char *paths[]={
        "/sys/module/lowmemorykiller/parameters/adj",
        "/sys/module/lowmemorykiller/parameters/minfree"
    };
    check(!unshare(CLONE_NEWNS));
    check(!mount(NULL,"/",NULL,MS_REC|MS_PRIVATE,NULL));
    for (unsigned i=0;i<2;i++) {
        const char *p=paths[i];
        struct statfs fs;
        struct stat st;
        check(!lstat(p,&st) && S_ISREG(st.st_mode));
        check(!statfs(p,&fs) && fs.f_type==SYSFS_MAGIC);
        check(!mount(p,p,NULL,MS_BIND,NULL));
        check(!mount(NULL,p,NULL,MS_BIND|MS_REMOUNT|MS_NOSUID|MS_NODEV|MS_NOEXEC,NULL));
        check(!chown(p,0,1000) && !chmod(p,0664));
    }
}

// Retain only the service's init.rc capabilities through exec. The NOROOT
// bit also prevents UID 0 storaged from regaining the caller's full set.
static void memory_identity(int lmk) {
    const gid_t groups[]={1000,3009}; // system, readproc
    const int uid=lmk?1069:0;         // lmkd, root
    const int gid=lmk?1069:1032;      // lmkd, package_info
    unsigned mask=lmk?((1u<<CAP_DAC_OVERRIDE)|(1u<<CAP_KILL)|(1u<<CAP_IPC_LOCK)|
                       (1u<<CAP_SYS_NICE)|(1u<<CAP_SYS_RESOURCE)):(1u<<CAP_DAC_READ_SEARCH);
    check(!prctl(PR_SET_SECUREBITS,SECBIT_NOROOT|SECBIT_NOROOT_LOCKED,0,0,0));
    check(!prctl(PR_SET_KEEPCAPS,1,0,0,0));
    check(!setgroups(lmk?2:0,groups) && !setgid(gid) && !setuid(uid));
    struct __user_cap_header_struct hdr={.version=_LINUX_CAPABILITY_VERSION_3,.pid=0};
    struct __user_cap_data_struct caps[2]={{.effective=mask,.permitted=mask,.inheritable=mask},{0}};
    check(!syscall(SYS_capset,&hdr,caps));
    check(!prctl(PR_SET_KEEPCAPS,0,0,0,0));
    check(!prctl(PR_CAP_AMBIENT,PR_CAP_AMBIENT_CLEAR_ALL,0,0,0));
    for (unsigned c=0;c<32;c++) if (mask&(1u<<c))
        check(!prctl(PR_CAP_AMBIENT,PR_CAP_AMBIENT_RAISE,c,0,0));
    check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
}

static void start_memory_service(int lmk) {
    const char *bin=lmk?"/system/bin/lmkd":"/system/bin/storaged";
    check(!access(bin,X_OK));
    pid_t child=fork();
    check(child>=0);
    if (!child) {
        android_env();
        int sock=-1;
        if (lmk) {
            memory_lmk_parameters();
            sock=inherited_socket("lmkd",SOCK_SEQPACKET,0660);
            int on=1;
            check(!setsockopt(sock,SOL_SOCKET,SO_PASSCRED,&on,sizeof(on)));
            check(!chown("/dev/socket/lmkd",1000,1000));
            // lmkd calls listen() itself on ANDROID_SOCKET_lmkd.
        } else {
            // The lab has no physical drives. Never open the optional
            // debugfs ext_csd file used on a phone.
            check(!setpriority(PRIO_PROCESS,0,10));
        }
        memory_identity(lmk);
        if (lmk) check(!access("/sys/module/lowmemorykiller/parameters/minfree",W_OK));
        for (int i=3;i<1024;i++) if (i!=sock) close(i);
        execl(bin,bin,(char *)NULL);
        _exit(127);
    }
    usleep(300000);
    int status=0;
    if (waitpid(child,&status,WNOHANG)==child)
        logmsg("%s exited status=%d\n",bin,status);
    else
        logmsg("%s pid=%d\n",bin,child);
}

static void start_memory_services(void) {
    struct statfs fs;
    check(!statfs("/data",&fs) && fs.f_type==TMPFS_MAGIC);
    private_dir("/data/misc_ce/0/storaged",0700,0,0);
    start_memory_service(1);
    start_memory_service(0);
}
