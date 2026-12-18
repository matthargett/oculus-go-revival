// SPDX-License-Identifier: GPL-2.0-only
// Exercise the signed framework's network daemon in its own namespace.
// Leave recovery USB, the physical interfaces and all boot policies alone.
#include <net/if.h>
#include <linux/sockios.h>
#include <sys/resource.h>
static void isolated_netd(void) {
    check(!mount("bpf","/sys/fs/bpf","bpf",MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
    pid_t pid=fork();
    check(pid>=0);
    if (!pid) {
        check(!unshare(CLONE_NEWNET));
        struct if_nameindex *interfaces=if_nameindex();
        check(interfaces && interfaces[0].if_name);
        int sock=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
        int lo=0;
        check(sock>=0);
        for (int i=0;interfaces[i].if_name;i++) {
            const char *name=interfaces[i].if_name;
            struct ifreq r={0};
            check(strlen(name)<sizeof(r.ifr_name));
            strcpy(r.ifr_name,name);
            check(!ioctl(sock,SIOCGIFFLAGS,&r));
            if (!strcmp(name,"lo")) { lo=1; continue; }
            // This kernel also creates empty, down virtual devices in
            // every new netns. No interface is moved into this namespace.
            check(!strcmp(name,"ip6_vti0") || !strcmp(name,"ip_vti0") ||
                  !strcmp(name,"ip6tnl0") || !strcmp(name,"sit0") ||
                  !strcmp(name,"dummy0") || !strcmp(name,"bond0"));
            check(!(r.ifr_flags&(IFF_UP|IFF_RUNNING)));
        }
        check(lo);
        close(sock);
        if_freenameindex(interfaces);
        logmsg("private netns has no external interfaces\n");
        android_env();
        struct rlimit locked={1073741824,1073741824};
        check(!setrlimit(RLIMIT_MEMLOCK,&locked));
        pid_t b=fork();
        check(b>=0);
        if(!b) {
            gid_t groups[]={1003,1073,3005,3007,3006,3004,1000};
            check(!setgroups(7,groups));
            for(int i=3;i<1024;i++) close(i);
            execl("/system/bin/bpfloader","bpfloader",(char*)NULL);
            _exit(127);
        }
        int status;
        check(waitpid(b,&status,0)==b);
        logmsg("bpfloader exit=%d\n",status);
        char done[PROP_VALUE_MAX]={0};
        __system_property_get("bpf.progs_loaded",done);
        if (status || strcmp(done,"1")) {
            logmsg("BPF property '%s', skipping netd\n",done);
            _exit(2);
        }
        int dns=inherited_socket("dnsproxyd",SOCK_STREAM,0660);
        int fw=inherited_socket("fwmarkd",SOCK_STREAM,0660);
        int mdns=inherited_socket("mdns",SOCK_STREAM,0660);
        check(!chown("/dev/socket/dnsproxyd",0,3003) && !chown("/dev/socket/fwmarkd",0,3003));
        for(int i=3;i<1024;i++) if(i!=dns && i!=fw && i!=mdns) close(i);
        gid_t group=3005;
        if(setgroups(1,&group) || prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(126);
        execl("/system/bin/netd","netd",(char*)NULL);
        _exit(127);
    }
    usleep(900000);
    int st;
    if (waitpid(pid,&st,WNOHANG)==pid) logmsg("netd exited status=%d\n",st);
    else logmsg("netd pid=%d\n",pid);
}
