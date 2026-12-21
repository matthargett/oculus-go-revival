// SPDX-License-Identifier: GPL-2.0-only
// Included only by the paired display observer. Keep proc descriptors for
// the same leader and worker across both windows, including rollback.
struct prism_worker {
    int app,task,pid,tid,policy;
    uid_t uid;
    const char *package;
};
static struct prism_worker prism={.app=-1,.task=-1};
enum { SF_CPUS=3, WARP_CPUS=12, ALL_CPUS=15 };
static int sf_moved,warp_moved;

static ssize_t prism_read(int dir,const char *file,char *buf,size_t size) {
    int fd=openat(dir,file,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return -1;
    ssize_t n=read(fd,buf,size-1);
    close(fd);
    if(n<=0)return -1;
    buf[n]=0;
    return n;
}

static const char *prism_name(int app) {
    static const char *const names[]={"org.gorevival.xr14.vulkan",
        "org.gorevival.xr14.gles","org.gorevival.xr14.dawn",NULL};
    char cmd[96];
    ssize_t n=prism_read(app,"cmdline",cmd,sizeof cmd);
    if(n>0 && memchr(cmd,0,n))
        for(int i=0;names[i];++i)if(!strcmp(cmd,names[i]))return names[i];
    return NULL;
}

static int prism_task(int dir,int pid,int tid,uid_t uid) {
    char status[2048],tag[80];
    if(prism_read(dir,"status",status,sizeof status)<0)return 0;
    snprintf(tag,sizeof tag,"\nTgid:\t%d\n",pid);
    if(!strstr(status,tag))return 0;
    snprintf(tag,sizeof tag,"\nPid:\t%d\n",tid);
    if(!strstr(status,tag))return 0;
    snprintf(tag,sizeof tag,"\nUid:\t%u\t%u\t%u\t%u\n",uid,uid,uid,uid);
    return strstr(status,tag)!=NULL;
}

static int prism_named(int task) {
    char b[24];
    return prism_read(task,"comm",b,sizeof b)==10 && !memcmp(b,"PrismWarp\n",10);
}

static int prism_verified(void) {
    struct stat want,got;
    struct sched_param sp={0};
    char path[96];
    if(prism.app<0 || prism.task<0 || prism.pid==prism.tid || !prism.package ||
       prism.pid==sf_trial.pid || prism.tid==sf_trial.pid ||
       prism_name(prism.app)!=prism.package || !prism_named(prism.task))return 0;
    snprintf(path,sizeof path,"/data/user/0/%s",prism.package);
    if(lstat(path,&got) || !S_ISDIR(got.st_mode) || got.st_uid!=prism.uid ||
       prism.uid<10000 || prism.uid>=20000 ||
       stat("/system/bin/app_process64",&want) || !S_ISREG(want.st_mode) ||
       fstatat(prism.app,"exe",&got,0) || want.st_dev!=got.st_dev || want.st_ino!=got.st_ino ||
       !prism_task(prism.app,prism.pid,prism.pid,prism.uid) ||
       !prism_task(prism.task,prism.pid,prism.tid,prism.uid) ||
       (prism.policy&~SCHED_RESET_ON_FORK)!=SCHED_OTHER ||
       sched_getscheduler(prism.tid)!=prism.policy ||
       sched_getparam(prism.tid,&sp) || sp.sched_priority)return 0;
    errno=0;
    return getpriority(PRIO_PROCESS,prism.tid)==-10 && !errno;
}

static int prism_id(const char *name) {
    char *end;
    long id=strtol(name,&end,10);
    return !*end && id>1 && id<=4194304?(int)id:0;
}

// No trigger-supplied PID, package or CPU mask. Count all named workers,
// including untrusted candidates, to reject ambiguous comparisons.
static int prism_unique(int index) {
    DIR *proc=opendir("/proc");
    if(!proc)return 0;
    const int flags=O_RDONLY|O_CLOEXEC|O_DIRECTORY|O_NOFOLLOW;
    int found=0,ok=1;
    struct dirent *e;
    while(ok) {
        errno=0;
        e=readdir(proc);
        if(!e){if(errno)ok=0;break;}
        int pid=prism_id(e->d_name);
        if(!pid)continue;
        int app=openat(dirfd(proc),e->d_name,flags);
        if(app<0)continue;
        const char *name=prism_name(app);
        if(!name){close(app);continue;}
        int task=openat(app,"task",flags);
        DIR *tasks=task>=0?fdopendir(task):NULL;
        if(!tasks){if(task>=0)close(task);close(app);ok=0;break;}
        struct dirent *t;
        while(ok) {
            errno=0;
            t=readdir(tasks);
            if(!t){if(errno)ok=0;break;}
            int tid=prism_id(t->d_name);
            if(!tid)continue;
            int td=openat(task,t->d_name,flags);
            if(td<0){ok=0;break;}
            if(!prism_named(td)){close(td);continue;}
            if(++found!=1){close(td);ok=0;break;}
            if(index==1) {
                struct stat st;
                if(fstat(app,&st)){close(td);ok=0;break;}
                prism=(struct prism_worker){app,td,pid,tid,sched_getscheduler(tid),st.st_uid,name};
                app=-1;
            } else {
                ok=pid==prism.pid && tid==prism.tid && name==prism.package;
                close(td);
            }
        }
        closedir(tasks);
        if(app>=0)close(app);
    }
    closedir(proc);
    return ok && found==1 && prism_verified();
}

static int split_mask(int warp) {
    cpu_set_t set;
    CPU_ZERO(&set);
    if(warp) {
        if(!prism_verified())return 0;
    } else if(!sf_policy(sf_trial.active?SF_FIFO_POLICY:sf_trial.policy,
                         sf_trial.active?SF_FIFO_PRIO:0))return 0;
    if(sched_getaffinity(warp?prism.tid:sf_trial.pid,sizeof set,&set))return 0;
    int mask=0;
    for(int c=0;c<CPU_SETSIZE;c++)if(CPU_ISSET(c,&set)){
        if(c>=4)return 0;
        mask|=1<<c;
    }
    return mask;
}

// Reverse only our own successful writes, while the exact target and
// expected current mask still match. Never widen a pre-existing restriction.
static int split_set(int warp,int undo) {
    int *moved=warp?&warp_moved:&sf_moved;
    int restricted=warp?WARP_CPUS:SF_CPUS;
    int wanted=undo?ALL_CPUS:restricted;
    if(*moved!=undo || split_mask(warp)!=(undo?restricted:ALL_CPUS))return 0;
    cpu_set_t set;
    CPU_ZERO(&set);
    for(int c=0;c<4;c++)if(wanted&(1<<c))CPU_SET(c,&set);
    if(sched_setaffinity(warp?prism.tid:sf_trial.pid,sizeof set,&set))return 0;
    *moved=!undo;
    return split_mask(warp)==wanted;
}

static int split_enter(int index) {
    return !sf_moved && !warp_moved && prism_unique(index) &&
           split_mask(0)==ALL_CPUS && split_mask(1)==ALL_CPUS &&
           sf_matches(sf_trial.policy,0) && split_set(0,0) &&
           (index==1 || split_set(1,0));
}

static void split_restore(void) {
    if(warp_moved)split_set(1,1);
    if(sf_moved)split_set(0,1);
}

static int split_leave(int index,int before) {
    int clean=!sf_moved && !warp_moved && split_mask(0)==ALL_CPUS && split_mask(1)==ALL_CPUS;
    dprintf(2,"sf_split trace=%d sf=3 warp=%x matched=%d restored=%d\n",
            index,index==1?ALL_CPUS:WARP_CPUS,before,clean);
    if(clean && index==2){close(prism.task);close(prism.app);prism.app=prism.task=-1;}
    return before && clean;
}
