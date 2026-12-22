// SPDX-License-Identifier: GPL-2.0-only
// Android starts and stops idmap2d through init. Recovery init lives outside
// the framework mount namespace. Mirror its connection lifetime inside the
// guest. Never relay commands, environment, paths or descriptors.
#include <poll.h>
#include <signal.h>
static const struct sockaddr_un idmap_addr={
    .sun_family=AF_UNIX,.sun_path="/data/misc/idmap-control"
};
static int idmap_request(void) {
    if (getuid()!=1000) return 1;
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    if (fd<0 || connect(fd,(const struct sockaddr *)&idmap_addr,sizeof(idmap_addr))) return 1;
    char b;
    return read(fd,&b,1)==0 ? 0 : 1;
}
static void idmap_listener(void) {
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    check(fd>=0 && !bind(fd,(const struct sockaddr *)&idmap_addr,sizeof(idmap_addr)));
    check(!chown(idmap_addr.sun_path,1000,1000) && !chmod(idmap_addr.sun_path,0600));
    check(!listen(fd,1));
    pid_t p=fork();
    check(p>=0);
    if (p) { close(fd); return; }
    if (setgroups(0,NULL) || setgid(1000) || setuid(1000) ||
        prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(9);
    for(int i=3;i<1024;i++) if(i!=fd) close(i);
    for (;;) {
        int client=accept4(fd,NULL,NULL,SOCK_CLOEXEC);
        if (client<0) _exit(10);
        struct ucred peer;
        socklen_t len=sizeof(peer);
        if (getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&len) || peer.uid!=1000) {
            close(client);
            continue;
        }
        pid_t child=fork();
        if (!child) {
            execl("/system/bin/idmap2d","idmap2d",(char*)NULL);
            _exit(127);
        }
        if (child>0) {
            int status;
            struct pollfd io={.fd=client,.events=POLLIN};
            while(waitpid(child,&status,WNOHANG)==0) {
                if(poll(&io,1,200)>0) {
                    kill(child,SIGTERM);
                    waitpid(child,&status,0);
                    break;
                }
            }
        }
        close(client);
    }
}
