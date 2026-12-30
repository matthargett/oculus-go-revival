// SPDX-License-Identifier: Apache-2.0
// Preload for the CTS rig: on a fatal signal, print one line to stderr with the faulting pc and
// the frame-pointer chain as module+offset, then die with the default action. Our own code.
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
static int (*realSigaction)(int,const struct sigaction *,struct sigaction *);
static char maps[1<<18];
static void where(uintptr_t pc,char *out,size_t n) {
    snprintf(out,n,"0x%lx",(unsigned long)pc);
    for(char *l=maps;l&&*l;) {
        char *e=strchr(l,'\n'); unsigned long lo,hi,fo; char perm[8],path[256]=""; char save=0; if(e){save=*e;*e=0;}
        int k=sscanf(l,"%lx-%lx %7s %lx %*s %*s %255s",&lo,&hi,perm,&fo,path);
        if(e)*e=save;
        if(k>=4&&pc>=lo&&pc<hi) { const char *s=strrchr(path,'/'); snprintf(out,n,"%s+0x%lx",*path?(s?s+1:path):"anon",(unsigned long)(pc-lo+fo)); return; }
        l=e?e+1:NULL;
    }
}
static void fatal(int sig,siginfo_t *si,void *ucv) {
    ucontext_t *uc=ucv; uintptr_t pc=uc->uc_mcontext.pc, fp=uc->uc_mcontext.regs[29], sp=uc->uc_mcontext.sp, lr=uc->uc_mcontext.regs[30];
    int fd=(int)syscall(__NR_openat,AT_FDCWD,"/proc/self/maps",O_RDONLY,0);
    if(fd>=0) { size_t n=0; ssize_t r; while(n<sizeof maps-1&&(r=read(fd,maps+n,sizeof maps-1-n))>0) n+=r; maps[n]=0; close(fd); }
    char w[300],line[3000]; where(pc,w,sizeof w);
    int n=snprintf(line,sizeof line,"\nRIGCRASH sig=%d addr=0x%lx pc=%s",sig,(unsigned long)(uintptr_t)si->si_addr,w);
    where(lr-4,w,sizeof w); n+=snprintf(line+n,sizeof line-n," lr=%s frames:",w);
    for(int i=0;i<24&&fp&&!(fp&7)&&fp>=sp&&fp-sp<(64u<<20);++i) {
        uintptr_t *f=(uintptr_t *)fp; where(f[1]-4,w,sizeof w);
        n+=snprintf(line+n,sizeof line-n," %s",w); if(n>(int)sizeof line-320) break;
        if(f[0]<=fp) break; fp=f[0];
    }
    line[n++]='\n'; (void)!write(2,line,n);
    const char *p=getenv("RIGCRASH_LOG");
    if(p) { int o=(int)syscall(__NR_openat,AT_FDCWD,p,O_WRONLY|O_CREAT|O_APPEND,0644); if(o>=0){ (void)!write(o,line+1,n-1); close(o);} }
    struct sigaction d; memset(&d,0,sizeof d); d.sa_handler=SIG_DFL; realSigaction(sig,&d,NULL);
    if(sig==SIGABRT) { raise(sig); _exit(128+sig); }   // a real fault re-executes and dies by default
}
#include <dlfcn.h>
static int ours(int sig) { return sig==SIGSEGV||sig==SIGBUS||sig==SIGILL||sig==SIGABRT||sig==SIGFPE||sig==SIGTRAP; }
// Node resets every signal to its default at start, and V8 may install a fault handler.
// Keep this one in place: report success and change nothing.
int sigaction(int sig,const struct sigaction *act,struct sigaction *old) {
    if(!realSigaction) realSigaction=dlsym(RTLD_NEXT,"sigaction");
    if(act && ours(sig)) { if(old) memset(old,0,sizeof *old); return 0; }
    return realSigaction(sig,act,old);
}
__attribute__((constructor)) static void install(void) {
    static char stack[1<<16]; stack_t ss={.ss_sp=stack,.ss_size=sizeof stack}; sigaltstack(&ss,NULL);
    struct sigaction a; memset(&a,0,sizeof a); a.sa_sigaction=fatal; a.sa_flags=SA_SIGINFO|SA_ONSTACK|SA_NODEFER; sigemptyset(&a.sa_mask);
    int sigs[]={SIGSEGV,SIGBUS,SIGILL,SIGABRT,SIGFPE,SIGTRAP};
    if(!realSigaction) realSigaction=dlsym(RTLD_NEXT,"sigaction");
    for(unsigned i=0;i<sizeof sigs/sizeof *sigs;++i) realSigaction(sigs[i],&a,NULL);
}
