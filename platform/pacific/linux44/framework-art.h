// SPDX-License-Identifier: GPL-2.0-only
// Use the identity and four file capabilities from the verified ART init.rc.
#include <linux/capability.h>
static void start_art_daemon(void) {
    pid_t pid=fork();
    check(pid>=0);
    if (!pid) {
        unsigned mask=(1u<<CAP_DAC_OVERRIDE)|(1u<<CAP_DAC_READ_SEARCH)|(1u<<CAP_FOWNER)|(1u<<CAP_CHOWN);
        check(!prctl(PR_SET_KEEPCAPS,1,0,0,0));
        check(!setgroups(0,NULL) && !setgid(1082) && !setuid(1082));
        struct __user_cap_header_struct hdr={.version=_LINUX_CAPABILITY_VERSION_3,.pid=0};
        struct __user_cap_data_struct caps[2]={{.effective=mask,.permitted=mask,.inheritable=mask},{0}};
        check(!syscall(SYS_capset,&hdr,caps));
        check(!prctl(PR_SET_KEEPCAPS,0,0,0,0));
        for (unsigned c=0;c<32;c++) if (mask&(1u<<c))
            check(!prctl(PR_CAP_AMBIENT,PR_CAP_AMBIENT_RAISE,c,0,0));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        for(int i=3;i<1024;i++) close(i);
#if TEST_ACTIVITIES
        // Binder unregisters the lazy service after its last reference.
        // Recovery init cannot restart a service in this private namespace.
        for (int run=0;run<20;run++) {
            pid_t daemon=fork();
            if (daemon<0) _exit(126);
            if (!daemon) {
                execl("/apex/com.android.art/bin/artd","artd",(char*)NULL);
                _exit(127);
            }
            int status;
            pid_t result;
            do result=waitpid(daemon,&status,0); while (result<0 && errno==EINTR);
            if (result!=daemon || !WIFEXITED(status) || WEXITSTATUS(status)) _exit(1);
            usleep(150000);
        }
        _exit(0);
#else
        execl("/apex/com.android.art/bin/artd","artd",(char*)NULL);
        _exit(127);
#endif
    }
    logmsg("artd pid=%d\n",pid);
}
