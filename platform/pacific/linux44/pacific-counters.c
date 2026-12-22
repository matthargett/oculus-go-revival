// SPDX-License-Identifier: GPL-2.0-only
// Pacific 4.4 lab only. Attach unprivileged-mode task counters and read A530
// device-wide events. Never change PMU policy, clocks or KGSL registers directly.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#ifndef __user
#define __user
#endif
#include "msm_kgsl.h"

#define N(a) (sizeof(a)/sizeof((a)[0]))
#define NS 1000000000ULL
#define MAX_TASKS 144
#define MAX_SEC 20
#ifndef PACIFIC_KEEP_SECONDS
#define PACIFIC_KEEP_SECONDS 50
#endif
#if PACIFIC_KEEP_SECONDS != 50 && PACIFIC_KEEP_SECONDS != 120
#error Unsupported counter lease duration
#endif

static const struct { const char *tag,*cmd; } apps[]={
    {"vulkan","org.gorevival.xr14.vulkan"}, {"gles","org.gorevival.xr14.gles"},
    {"dawn","org.gorevival.xr14.dawn"}, {"home","org.gorevival.xr14.home"},
    {"cinema","org.gorevival.cinema14"}
};
static const struct {uint32_t type,config;const char *name;} cpu[]={
    {PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES,"cycles"},
    {PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS,"insns"},
    {PERF_TYPE_HARDWARE, PERF_COUNT_HW_BRANCH_MISSES,"branch_misses"},
    {PERF_TYPE_HW_CACHE, PERF_COUNT_HW_CACHE_L1D | PERF_COUNT_HW_CACHE_RESULT_MISS<<16,"l1d_refill"},
    // Kryo uses the generic PMUv3 map, which lacks the L1I and branch
    // instruction aliases. 0x01 is the architectural L1I refill, subject
    // to actual hardware support. The mapped BPU access event is 0x12.
    {PERF_TYPE_RAW, 0x01,"l1i_refill"},
    {PERF_TYPE_HW_CACHE, PERF_COUNT_HW_CACHE_BPU,"branch_predictions"},
    {PERF_TYPE_HARDWARE, PERF_COUNT_HW_CACHE_REFERENCES,"l1d_access"}
};
#if PACIFIC_GPU_AUDIT
// QUERY is the kernel's software slot table, not silicon readback.
static void gpu_inventory(int fd,const char *when){
    if(fd<0)return;
#if PACIFIC_TILE
    static const unsigned groups[]={7,8,9,10,11,23,24};
#else
    static const unsigned groups[]={7,8,9,10,24};
#endif
    for(size_t i=0;i<N(groups);++i){
        unsigned table[16]={0};
        struct kgsl_perfcounter_query q={.groupid=groups[i],.countables=table,.count=N(table)};
        int rc=ioctl(fd,IOCTL_KGSL_PERFCOUNTER_QUERY,&q);
        int err=rc?errno:0;
        printf("PMU inventory when=%s group=%u size=%u errno=%d",when,groups[i],q.max_counters,err);
        if(!rc)for(unsigned j=0;j<q.max_counters&&j<N(table);++j)printf(" slot%u=%u",j,table[j]);
        printf("\n");
    }
}
#endif
// msm_kgsl.h groups. Countables from freedreno A5xx register database,
// a5xx.xml. GMEM and local-memory activity are not counts of spills.
static const struct { unsigned group,id; const char *name; } gpu[]={
#if PACIFIC_GPU_AUDIT
    {7,4,"ras_super_tiles"},{7,5,"ras_8x4"},{7,7,"ras_full_super"},{7,0,"ras_busy"},
    {8,1,"uche_stall_vbif"},{8,4,"uche_tp_beats"},{8,8,"uche_sp_beats"},
    {8,9,"uche_tp_read"},{8,13,"uche_sp_read"},{8,0,"uche_busy"},
#else
    {7,4,"ras_super_tiles"},{7,5,"ras_8x4"},{7,7,"ras_full_super"},{7,8,"ras_full_8x4"},
    {8,1,"uche_stall_vbif"},{8,4,"uche_tp_beats"},{8,8,"uche_sp_beats"},
    {8,9,"uche_tp_read"},{8,13,"uche_sp_read"},{8,15,"uche_sp_write"},
#endif
#if PACIFIC_TILE
    {8,17,"uche_vsc_write"},{8,29,"uche_gmem_beats"},
    {11,0,"rb_busy"},{11,1,"rb_stall_ccu"},{11,16,"rb_color_write"},{11,17,"rb_pass"},
    {23,0,"vsc_busy"},{23,3,"vsc_eot"},
#endif
    {9,6,"tp_l1_req"},{9,7,"tp_l1_miss"},
    {10,0,"sp_busy"},
#if PACIFIC_LM
    {10,27,"sp_lm_load"},{10,28,"sp_lm_store"},
#if PACIFIC_GPU_AUDIT
    // Leave room for the bank conflict event and the kernel SP users.
#else
    {10,30,"sp_gm_load"},{10,31,"sp_gm_store"},
#endif
    {10,62,"sp_lm_ch0"},{10,63,"sp_lm_ch1"},
#else
    {10,4,"sp_stall_tp"},
    {10,38,"fs_tex"},{10,41,"fs_full_alu"},{10,42,"fs_half_alu"},
    {10,52,"sp_ic_req"},{10,53,"sp_ic_miss"},
#endif
    {10,60,"gpr_read"},{10,61,"gpr_write"},{10,64,"lm_bank_conflict"},
    {24,9,"gmem_read"},{24,10,"gmem_write"},{24,5,"color_blocks"},{24,7,"color_hit"}
};
struct sample { uint64_t val,enabled,running; };
struct statrow {uint64_t minflt,majflt,ut,st,birth;};
struct target {
    const char *label,*cmd;
    int pid;
};
struct task {
    int tid,fd[N(cpu)];
    struct target *p;
    struct sample start[N(cpu)],stop[N(cpu)];
    char name[16];
    struct statrow first,last;
};
static struct task tasks[MAX_TASKS];
// Default samples carry TID, CPU and time. The opt-in probe uses a
// separate input layout for the foreground application's threads only.
#define RING_PAGE 4096
#if PACIFIC_FAULT_SITES
#define MAX_FAULTS 12288
static unsigned app_pid;
#else
#define MAX_FAULTS 8192
#endif
struct fault {
    struct perf_event_header h;
    uint32_t pid, tid;
    uint64_t ns;
    uint32_t cpu, reserved;
};
_Static_assert(sizeof(struct fault)==32,"PMU record size");
struct fault_stream {
    int fd;
    struct perf_event_mmap_page *map;
    size_t bytes;
};
static struct fault_stream stream[MAX_TASKS][2];
static struct fault faults[MAX_FAULTS];
static uint8_t fault_kind[MAX_FAULTS];
static unsigned nfault, fail, skipped, bad, throttled;
static uint64_t lost;
static void open_fault_streams(size_t n){
    nfault=fail=skipped=bad=throttled=0;
    lost=0;
    int error=0;
    for(size_t i=0;i<n;i++)for(int k=0;k<2;k++){
        struct perf_event_attr a={.size=sizeof a,.type=PERF_TYPE_SOFTWARE,
            .config=k?PERF_COUNT_SW_PAGE_FAULTS_MAJ:PERF_COUNT_SW_PAGE_FAULTS_MIN,
            .sample_period=1,.sample_type=PERF_SAMPLE_TID|PERF_SAMPLE_TIME|PERF_SAMPLE_CPU,
            .use_clockid=1,.clockid=CLOCK_MONOTONIC,.disabled=1};
#if PACIFIC_FAULT_SITES
        int with_sites=(unsigned)tasks[i].p->pid==app_pid;
        if(with_sites){
            a.sample_type|=PERF_SAMPLE_IP|PERF_SAMPLE_ADDR|PERF_SAMPLE_REGS_USER;
            a.sample_regs_user=UINT64_C(1)<<30; // AArch64 LR
        }
#endif
        struct fault_stream *s=&stream[i][k];
        s->fd=syscall(__NR_perf_event_open,&a,tasks[i].tid,-1,-1,PERF_FLAG_FD_CLOEXEC);
        if(s->fd<0){error=errno;fail++;continue;}
        // The ART profile writer can fault over a thousand pages in a burst.
        // Vulkan scene and warp tasks fault several hundred pages per second.
        const char *name=tasks[i].name;
        size_t pages=k?1:!strcmp(name,"Profile_Saver")?16:
#if PACIFIC_KEEP
                     (!strncmp(name,"Cinema",6)||!strcmp(name,"Jit_thread_pool"))?8:
#endif
                     (!strcmp(name,"PrismWarp")||!strncmp(name,"Thread-",7))?4:1;
#if PACIFIC_FAULT_SITES
        if(with_sites)pages*=2;
#endif
        s->bytes=RING_PAGE*pages;
        s->map=mmap(NULL,RING_PAGE+s->bytes,PROT_READ|PROT_WRITE,MAP_SHARED,s->fd,0);
        if(s->map==MAP_FAILED){error=errno;goto failed;}
        if(s->map->data_offset==RING_PAGE&&s->map->data_size==s->bytes&&
           !ioctl(s->fd,PERF_EVENT_IOC_ENABLE,0))continue;
        error=errno;
        munmap(s->map,RING_PAGE+s->bytes);
failed:
        fail++;close(s->fd);s->fd=-1;
    }
    printf("PMU streams requested=%zu failed=%u errno=%d\n",n*2,fail,error);
}
static void ring_copy(size_t bytes,void *dst,const uint8_t *data,uint64_t pos,size_t size){
    size_t offset=pos%bytes;
    size_t part=bytes-offset;
    if(part>size)part=size;
    memcpy(dst,data+offset,part);
    if(part<size)memcpy((uint8_t*)dst+part,data,size-part);
}
#if PACIFIC_FAULT_SITES
#include "fault-sites.h"
static void drain(struct perf_event_mmap_page *m,int tid,int k,size_t bytes,int with_sites){
#else
static void drain(struct perf_event_mmap_page *m,int tid,int k,size_t bytes){
#endif
    const uint8_t *data=(const uint8_t*)m+RING_PAGE;
    uint64_t tail=m->data_tail;
    uint64_t head=__atomic_load_n(&m->data_head,__ATOMIC_ACQUIRE);
    if(head-tail>bytes){bad++;tail=head;}
    while(head-tail>=sizeof(struct perf_event_header)){
        struct perf_event_header h;
        ring_copy(bytes,&h,data,tail,sizeof h);
        if(h.size<sizeof h||h.size>head-tail)break;
#if PACIFIC_FAULT_SITES
        if(h.type==PERF_RECORD_SAMPLE&&with_sites){
            struct fault item;
            struct attribution site;
            if(!decode_site(bytes,data,tail,h.size,&item,&site)||item.tid!=(uint32_t)tid)bad++;
            else if(nfault==MAX_FAULTS)skipped++;
            else{
                sites[nfault]=site;
                faults[nfault]=item;
                fault_kind[nfault++]=k;
            }
        }else
#endif
        if(h.type==PERF_RECORD_SAMPLE&&h.size==sizeof(struct fault)){
            struct fault item;
            ring_copy(bytes,&item,data,tail,sizeof item);
            if(item.tid!=(uint32_t)tid)bad++;
            else if(nfault==MAX_FAULTS)skipped++;
            else{faults[nfault]=item;fault_kind[nfault++]=k;}
        }else if(h.type==PERF_RECORD_LOST && h.size>=24){
            uint64_t v;ring_copy(bytes,&v,data,tail+16,8);lost+=v;
        }else if(h.type==PERF_RECORD_THROTTLE||h.type==PERF_RECORD_UNTHROTTLE){
            throttled++;
        }else bad++;
        tail+=h.size;
    }
    if(head!=tail)bad++;
    __atomic_store_n(&m->data_tail,head,__ATOMIC_RELEASE);
}
static void collect_faults(size_t n,int end){
    for(size_t i=0;i<n;i++)for(int k=0;k<2;k++){
        struct fault_stream *s=&stream[i][k];
        if(s->fd<0)continue;
        if(end)ioctl(s->fd,PERF_EVENT_IOC_DISABLE,0);
#if PACIFIC_FAULT_SITES
        drain(s->map,tasks[i].tid,k,s->bytes,(unsigned)tasks[i].p->pid==app_pid);
#else
        drain(s->map,tasks[i].tid,k,s->bytes);
#endif
        if(end){munmap(s->map,RING_PAGE+s->bytes);close(s->fd);s->fd=-1;}
    }
}
static void report_faults(int64_t first,int64_t last){
    printf("PMU rings records=%u lost=%"PRIu64" skipped=%u bad=%u throttle=%u\n",
           nfault,lost,skipped,bad,throttled);
    for(unsigned i=0;i<nfault;i++){
        const struct fault *e=&faults[i];
        if((int64_t)e->ns<first||(int64_t)e->ns>=last)continue;
#if PACIFIC_FAULT_SITES
        printf("PMU fault ns=%"PRIu64" pid=%u tid=%u cpu=%u major=%u",
               e->ns,e->pid,e->tid,e->cpu,fault_kind[i]);
        if(e->pid==app_pid)report_site(i);
        putchar('\n');
#else
        printf("PMU fault ns=%"PRIu64" pid=%u tid=%u cpu=%u major=%u\n",
               e->ns,e->pid,e->tid,e->cpu,fault_kind[i]);
#endif
    }
}

static int64_t now(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (int64_t)ts.tv_sec*NS+ts.tv_nsec;
}
static ssize_t get(const char *path,char *buf,size_t size){
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return -1;
    ssize_t n=read(fd,buf,size-1);
    close(fd);
    if(n>0)buf[n]=0;
    return n;
}
static int positive(const char *s) {
    if(*s<'1'||*s>'9')return 0;
    int n=0;
    while(*s){
        if(!isdigit((unsigned char)*s)||n>1000000)return 0;
        n=n*10+*s++-'0';
    }
    return n;
}
static int parse(char *buf,struct statrow *out,char *name){
    char *p=strrchr(buf,')'),*b=strchr(buf,'(');
    if(!p||!b||p<=b||p[1]!=' ')return -1;
    if(name){
        size_t i=0;
        while(++b<p && i<15) {
            int c=(unsigned char)*b;
            name[i++]=isalnum(c)||c=='_'||c=='-'||c=='.'?c:'_';
        }
        name[i]=0;
    }
    p+=2;
    for(int i=3;i<=22;i++){
        if(!*p)return -1;
        char *q=strchr(p,' ');
        if(!q)return -1;
        uint64_t *v=i==10?&out->minflt:i==12?&out->majflt:i==14?&out->ut:
                    i==15?&out->st:i==22?&out->birth:NULL;
        if(v){
            char *e; *v=strtoull(p,&e,10);
            if(e==p||e!=q)return -1;
        }
        p=q+1;
    }
    return 0;
}
static int stats(int pid,int tid,struct statrow *out,char *name){
    char path[80],buf[1024];
    if(tid)snprintf(path,sizeof path,"/proc/%d/task/%d/stat",pid,tid);
    else snprintf(path,sizeof path,"/proc/%d/stat",pid);
    return get(path,buf,sizeof buf)<=0?-1:parse(buf,out,name);
}
static void identify(struct target *targets,size_t count){
    DIR *d=opendir("/proc");
    if(!d)return;
    struct dirent *ent;
    while((ent=readdir(d))){
        int pid=positive(ent->d_name);
        if(!pid)continue;
        char path[64],buf[256];
        snprintf(path,sizeof path,"/proc/%d/cmdline",pid);
        if(get(path,buf,sizeof buf)<1)continue;
        for(size_t i=0;i<count;i++)if(!strcmp(targets[i].cmd,buf)){
            if(targets[i].pid)targets[i].pid=-1;
            else targets[i].pid=pid;
        }
    }
    closedir(d);
}
static size_t attach(struct target *p,size_t n){
    if(p->pid<=0)return n;
    char path[64];
    snprintf(path,sizeof path,"/proc/%d/task",p->pid);
    DIR *d=opendir(path);
    if(!d)return n;
    struct dirent *ent;
    int nr[N(cpu)]={0},err[N(cpu)]={0},omitted=0;
    size_t before=n;
    while((ent=readdir(d))){
        int tid=positive(ent->d_name);
        if(!tid)continue;
        if(n==MAX_TASKS){omitted++;continue;}
        struct task *t=&tasks[n];
        if(stats(p->pid,tid,&t->first,t->name)){omitted++;continue;}
        n++;t->p=p;t->tid=tid;
        for(size_t j=0;j<N(cpu);j++){
            struct perf_event_attr a={.type=cpu[j].type,.size=sizeof a,
                .config=cpu[j].config,.exclude_kernel=1,.exclude_hv=1,
                .read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING};
            t->fd[j]=syscall(__NR_perf_event_open,&a,tid,-1,-1,PERF_FLAG_FD_CLOEXEC);
            if(t->fd[j]<0)err[j]=errno;
            else nr[j]++;
        }
    }
    closedir(d);
    printf("PMU attach target=%s pid=%d tids=%zu omitted=%d\n",p->label,p->pid,n-before,omitted);
    for(size_t j=0;j<N(cpu);j++)if(err[j])
        printf("PMU open target=%s key=%s success=%d errno=%d\n",p->label,cpu[j].name,nr[j],err[j]);
    return n;
}
static int sample(int fd,struct sample *s){
    return fd<0||read(fd,s,sizeof *s)!=sizeof *s?-1:0;
}
static void read_cpu(size_t n,int end){
    for(size_t i=0;i<n;i++){
        struct task *t=&tasks[i];
        struct statrow row={0};
        if(!stats(t->p->pid,t->tid,&row,NULL)&&row.birth==t->first.birth){
            if(end)t->last=row;
            else t->first=row;
        }
        for(size_t j=0;j<N(cpu);j++)if(t->fd[j]>=0){
            if(sample(t->fd[j],end?&t->stop[j]:&t->start[j])){
                close(t->fd[j]);t->fd[j]=-1;
            }
        }
    }
}
static int valid(const struct statrow *a,const struct statrow *b){
    return a->birth && a->birth==b->birth && a->minflt<=b->minflt && a->majflt<=b->majflt &&
           a->ut<=b->ut && a->st<=b->st;
}
static void print_stat(const struct statrow *a,const struct statrow *b){
    printf(" minflt=%"PRIu64" majflt=%"PRIu64" ut=%"PRIu64" st=%"PRIu64,
           b->minflt-a->minflt,b->majflt-a->majflt,b->ut-a->ut,b->st-a->st);
}
static void report_cpu(size_t n){
    for(size_t i=0;i<n;i++){
        struct task *t=&tasks[i];
        printf("PMU task target=%s tid=%d comm=%s",t->p->label,t->tid,t->name);
        if(valid(&t->first,&t->last))print_stat(&t->first,&t->last);
        else printf(" stat_invalid=1");
        for(size_t j=0;j<N(cpu);j++)if(t->fd[j]>=0){
            close(t->fd[j]);
            struct sample a=t->start[j],b=t->stop[j];
            if(b.val<a.val||b.running<=a.running||b.enabled<a.enabled||
               b.running-a.running>b.enabled-a.enabled)continue;
            printf(" %s=%"PRIu64"/%"PRIu64"/%"PRIu64,cpu[j].name,b.val-a.val,
                   b.running-a.running,b.enabled-a.enabled);
        }
        printf("\n");
    }
}
#if PACIFIC_KEEP
// Experimental control. Preserve the first Home GET references until
// Cinema completes, or release them after the configured idle timeout.
// Further GETs use the driver's existing reference-counted selectors.
static struct {
    int fd;
    unsigned n;
    int64_t expires;
    struct kgsl_perfcounter_read_group pairs[N(gpu)];
} held={.fd=-1};
static void release_held(void){
    if(held.fd<0)return;
    unsigned errors=0;
    for(unsigned i=0;i<held.n;i++){
        struct kgsl_perfcounter_put q={.groupid=held.pairs[i].groupid,.countable=held.pairs[i].countable};
        if(ioctl(held.fd,IOCTL_KGSL_PERFCOUNTER_PUT,&q))errors++;
    }
    close(held.fd);
    printf("PMU lease released=%u errors=%u ns=%"PRId64"\n",held.n-errors,errors,now());
    held.fd=-1;
}
#endif

static void collect(int app,int seconds){
    struct target p[]={
        {.label=apps[app].tag,.cmd=apps[app].cmd},
        {.label="sf",.cmd="/system/bin/surfaceflinger"},
        {.label="hwc",.cmd="/vendor/bin/hw/android.hardware.graphics.composer@2.1-service"}
    };
    printf("PMU begin app=%s ns=%"PRId64" uid=%d seconds=%d hz=%ld\n",
           p[0].label,now(),getuid(),seconds,sysconf(_SC_CLK_TCK));
    identify(p,N(p));
    if(p[0].pid<=0){
        printf("PMU end app=%s missing=1\n",p[0].label);
        return;
    }
    memset(tasks,0,sizeof tasks);
    size_t n=0;
    for(size_t i=0;i<N(p);i++){
        if(p[i].pid<=0)printf("PMU missing target=%s\n",p[i].label);
        else n=attach(&p[i],n);
    }
    int fd=open("/dev/kgsl-3d0",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    struct kgsl_devinfo dev={0};
    struct kgsl_device_getproperty prop={.type=KGSL_PROP_DEVICE_INFO,.value=&dev,.sizebytes=sizeof dev};
    if(fd<0||ioctl(fd,IOCTL_KGSL_DEVICE_GETPROPERTY,&prop)||(dev.chip_id>>8)!=0x50300){
        printf("PMU gpu_unavailable chip=%x errno=%d\n",dev.chip_id,errno);
        if(fd>=0)close(fd);
        fd=-1;
    }
#if PACIFIC_TILE
    if(fd>=0)printf("PMU tile gmem_bytes=%zu\n",(size_t)dev.gmem_sizebytes);
#endif
    struct kgsl_perfcounter_read_group values[N(gpu)]={0};
    struct kgsl_perfcounter_read g={.reads=values};
    const char *names[N(gpu)];
#if PACIFIC_GPU_AUDIT
    gpu_inventory(fd,"before");
    for(size_t k=0;fd>=0&&k<N(gpu);k++){
        size_t i=PACIFIC_REVERSE?N(gpu)-1-k:k;
#else
    for(size_t i=0;fd>=0&&i<N(gpu);i++){
#endif
        struct kgsl_perfcounter_get q={.groupid=gpu[i].group,.countable=gpu[i].id};
        if(ioctl(fd,IOCTL_KGSL_PERFCOUNTER_GET,&q)){
            printf("PMU gpu_open key=%s errno=%d\n",gpu[i].name,errno);continue;
        }
#if PACIFIC_GPU_AUDIT
        printf("PMU slot key=%s group=%u id=%u lo=%u hi=%u\n",
               gpu[i].name,q.groupid,q.countable,q.offset,q.offset_hi);
#endif
        names[g.count]=gpu[i].name;
        values[g.count++]=(struct kgsl_perfcounter_read_group){q.groupid,q.countable,0};
    }
#if PACIFIC_GPU_AUDIT
    gpu_inventory(fd,"assigned");
#endif
    uint64_t series[MAX_SEC+1][N(gpu)]={{0}};
    int64_t stamps[MAX_SEC+1]={0};
    int ok[MAX_SEC+1]={0},gpu_error=0;
    struct statrow process[MAX_SEC+1][N(p)]={0};
#if PACIFIC_FAULT_SITES
    site_snapshot(p[0].pid);
#endif
    open_fault_streams(n);
    int64_t start=now();
    read_cpu(n,0);
    int64_t base=now();
    for(int i=0;i<=seconds;i++){
        if(i){
            struct timespec ts={.tv_sec=base/NS+i,.tv_nsec=base%NS};
            while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,NULL)==EINTR){}
        }
        stamps[i]=now();
        if(g.count && ioctl(fd,IOCTL_KGSL_PERFCOUNTER_READ,&g)==0){
            ok[i]=1;
            for(size_t j=0;j<g.count;j++)series[i][j]=values[j].value;
        }else if(g.count)gpu_error=errno;
        collect_faults(n,0);
        for(size_t k=0;k<N(p);k++)if(p[k].pid>0)stats(p[k].pid,0,&process[i][k],NULL);
    }
    read_cpu(n,1);
    int64_t finish=now();
    collect_faults(n,1);
#if PACIFIC_GPU_AUDIT
    gpu_inventory(fd,"sampled");
    for(int i=0;i<=seconds;i++){
        printf("PMU absolute tick=%d ns=%"PRId64" ok=%d",i,stamps[i],ok[i]);
        if(ok[i])for(size_t j=0;j<g.count;j++)printf(" %s=%"PRIu64,names[j],series[i][j]);
        printf("\n");
    }
#endif
    if(gpu_error)printf("PMU gpu_error errno=%d\n",gpu_error);
#if PACIFIC_KEEP
    if(fd>=0&&held.fd<0&&g.count&&!strcmp(p[0].label,"home")){
        held.fd=fd;
        held.n=g.count;
        memcpy(held.pairs,values,g.count*sizeof(*values));
        printf("PMU lease acquired=%u ns=%"PRId64"\n",held.n,now());
    }else
#endif
    {
        for(size_t j=0;j<g.count;j++){
            struct kgsl_perfcounter_put q={.groupid=values[j].groupid,.countable=values[j].countable};
            if(ioctl(fd,IOCTL_KGSL_PERFCOUNTER_PUT,&q))
                printf("PMU release key=%s errno=%d\n",names[j],errno);
        }
        if(fd>=0)close(fd);
    }
#if PACIFIC_KEEP
    if(!strcmp(p[0].label,"cinema"))release_held();
    held.expires=now()+PACIFIC_KEEP_SECONDS*1000000000LL;
#endif
    printf("PMU timing start_ns=%"PRId64" stop_ns=%"PRId64" first_ns=%"PRId64" last_ns=%"PRId64"\n",
           start,finish,stamps[0],stamps[seconds]);
    for(int i=1;i<=seconds;i++){
        printf("PMU gpu tick=%d ns=%"PRId64" ok=%d",i,stamps[i],ok[i]&&ok[i-1]);
        if(ok[i]&&ok[i-1])for(size_t j=0;j<g.count;j++){
            if(series[i][j]<series[i-1][j])continue;
            printf(" %s=%"PRIu64,names[j],series[i][j]-series[i-1][j]);
        }
        printf("\n");
        for(size_t k=0;k<N(p);k++){
            struct statrow *a=&process[i-1][k],*b=&process[i][k];
            if(!valid(a,b))continue;
            printf("PMU proc tick=%d target=%s",i,p[k].label);
            print_stat(a,b);
            printf("\n");
        }
    }
    report_faults(stamps[0],stamps[seconds]);
    report_cpu(n);
    printf("PMU end app=%s ns=%"PRId64"\n",p[0].label,now());
}
static int lookup(const char *s,size_t n){
    if(n&&s[n-1]=='\n')n--;
    for(size_t i=0;i<N(apps);i++)if(n==strlen(apps[i].tag)&&!memcmp(s,apps[i].tag,n))return i;
    return -1;
}
static int request(int d){
    const char *name="pmu-request";
    struct stat a,b;
    if(fstatat(d,name,&a,AT_SYMLINK_NOFOLLOW)||!S_ISREG(a.st_mode)||
       a.st_uid!=2000||a.st_nlink!=1||a.st_size<1||a.st_size>12)return -1;
    int f=openat(d,name,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(f<0)return -1;
    char buf[16];
    int rc=-1;
    if(!fstat(f,&b)&&a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
       b.st_uid==2000&&b.st_nlink==1&&S_ISREG(b.st_mode)&&read(f,buf,sizeof buf)==a.st_size){
        int i=lookup(buf,a.st_size);
        if(i>=0&&!unlinkat(d,name,0))rc=i;
    }
    close(f);
    return rc;
}
int main(int argc,char **argv){
    if(argc!=3)return 2;
    int watch=!strcmp(argv[1],"--watch"),seconds=positive(argv[watch?2:1]);
    if(!seconds||seconds>MAX_SEC)return 2;
    setvbuf(stdout,NULL,_IONBF,0);
    if(!watch){
        int app=lookup(argv[2],strlen(argv[2]));
        if(app<0)return 2;
        collect(app,seconds);
#if PACIFIC_KEEP
        release_held();
#endif
        return 0;
    }
    int d=open("/data/local/tmp",O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(d<0){printf("PMU watch_failed errno=%d\n",errno);return 1;}
    printf("PMU watch uid=%d seconds=%d\n",getuid(),seconds);
    for(int i=0;i<24;){
#if PACIFIC_KEEP
        if(held.fd>=0&&now()>=held.expires)release_held();
#endif
        int app=request(d);
        if(app>=0){collect(app,seconds);i++;}
        usleep(200000);
    }
#if PACIFIC_KEEP
    release_held();
#endif
    close(d);
    return 0;
}
