// SPDX-License-Identifier: Apache-2.0
// Fake KGSL kernel layer, LD_PRELOAD for arm64 Android processes (bionic), meant for qemu-user.
// It answers the ioctls libgsl makes on /dev/kgsl-3d0 well enough for the user-space driver to
// create devices, allocate memory, record and "submit" command streams. Nothing is rendered:
// submissions retire immediately and GPU memory is plain shared memory.
//
// Environment:
//   FAKE_KGSL_LOG=path     append one line per ioctl / open / mmap on the fake device
//   FAKE_KGSL_CHIP=0x..    chip id reported (default 0x05030002, Adreno 530 v3)
//   FAKE_KGSL_VERBOSE=1    also log to stderr
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>
#include <linux/ioctl.h>
#include "msm_kgsl.h"

#define MAXFD 1024
enum { FD_NONE=0, FD_KGSL, FD_FENCE, FD_ION };
static unsigned char fdkind[MAXFD];
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static int logfd=-2, verbose=0, backing=-1;
static uint32_t chip=0x05030002;

// ---- raw syscalls (never re-enter the interposed symbols)
static long rawOpenat(int dfd,const char *p,int fl,int mode){ return syscall(__NR_openat,dfd,p,fl,mode); }
static void *rawMmap(void *a,size_t l,int pr,int fl,int fd,off_t o){ return (void*)syscall(__NR_mmap,a,l,pr,fl,fd,o); }

static void init(void) {
    if(logfd!=-2) return;
    const char *p=getenv("FAKE_KGSL_LOG");
    logfd=p?(int)rawOpenat(AT_FDCWD,p,O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0644):-1;
    if(logfd>=0 && logfd<100) { int n=fcntl(logfd,F_DUPFD_CLOEXEC,900); if(n>=0){ syscall(__NR_close,logfd); logfd=n; } }
    const char *v=getenv("FAKE_KGSL_VERBOSE"); verbose=v&&*v&&*v!='0';
    const char *c=getenv("FAKE_KGSL_CHIP"); if(c) chip=(uint32_t)strtoul(c,NULL,0);
}
static void say(const char *fmt,...) {
    init();
    if(logfd<0 && !verbose) return;
    char b[600]; int n=snprintf(b,sizeof b,"[kgsl %d] ",(int)getpid());
    va_list a; va_start(a,fmt); n+=vsnprintf(b+n,sizeof b-n-1,fmt,a); va_end(a);
    if(n>(int)sizeof b-2) n=sizeof b-2;
    b[n++]='\n';
    if(logfd>=0) (void)!write(logfd,b,n);
    if(verbose) (void)!write(2,b,n);
}

// ---- ioctl names
static const struct { unsigned long cmd; const char *name; } names[]={
#define N(x) {x,#x},
#include "ioctl_names.inc"
#undef N
};
static const char *nameOf(unsigned long cmd) {
    for(size_t i=0;i<sizeof names/sizeof names[0];++i) if(names[i].cmd==cmd) return names[i].name;
    return "?";
}

// ---- GPU memory: one sparse shared file backs every allocation, offset = slot
struct Mem { unsigned id; uint64_t gpuaddr,size,flags,boff; void *cpu; int live; int cpumap; int imported; };
// The table is large so that a test meets the driver's limits, not this layer's. FAKE_KGSL_MAXMEM
// lowers the number of live objects on purpose: allocation then fails with ENOMEM, which shows
// how the driver takes a refusal from the kernel.
#define MAXMEM (1<<18)
static struct Mem mems[MAXMEM];
static int memHi, memLive, memCap=MAXMEM, memPeak;
static unsigned nextId=1;
static uint64_t nextBoff=0x10000, nextGpu=0x500000000ull;   // KGSL_IOMMU_VA_BASE64
#define MEMSTORE_GPU 0xfc000000ull
#define MEMSTORE_SIZE 0x8000
static uint64_t memstoreBoff;
static uint32_t *memstore;

static void needBacking(void) {
    if(backing>=0) return;
    int fd=(int)syscall(__NR_memfd_create,"fake-kgsl",0);
    if(fd<0) { char t[]="/tmp/fakekgslXXXXXX"; fd=mkstemp(t); unlink(t); }
    backing=fcntl(fd,F_DUPFD,901); syscall(__NR_close,fd);
    (void)!ftruncate(backing,(off_t)1<<36);
    memstoreBoff=0; // first 64K reserved
    memstore=rawMmap(NULL,MEMSTORE_SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,backing,memstoreBoff);
}
static struct Mem *newMem(uint64_t size,uint64_t flags) {
    static int capRead;
    if(!capRead) { capRead=1; const char *e=getenv("FAKE_KGSL_MAXMEM"); if(e&&atoi(e)>0&&atoi(e)<MAXMEM) memCap=atoi(e); }
    if(memLive>=memCap) return NULL;
    static int hint;
    if(hint>memHi) hint=0;
    for(int n=0,i=hint;n<=memHi&&n<MAXMEM;++n,i=(i+1>memHi||i+1>=MAXMEM)?0:i+1) if(!mems[i].live) {
        struct Mem *m=&mems[i]; memset(m,0,sizeof *m); m->live=1; m->id=nextId++;
        hint=i+1; if(i>=memHi&&memHi<MAXMEM) memHi=i+1;
        if(++memLive>memPeak) memPeak=memLive;
        m->size=(size+0xfff)&~0xfffull; m->flags=flags; m->boff=nextBoff; nextBoff+=m->size+0x1000;
        return m;
    }
    return NULL;
}
static void dropMem(struct Mem *m){ m->live=0; --memLive; }
static struct Mem *byId(unsigned id){ for(int i=0;i<memHi;++i) if(mems[i].live&&mems[i].id==id) return &mems[i]; return NULL; }
static struct Mem *byGpu(uint64_t a){ for(int i=0;i<memHi;++i) if(mems[i].live&&mems[i].gpuaddr&&a>=mems[i].gpuaddr&&a<mems[i].gpuaddr+mems[i].size) return &mems[i]; return NULL; }
// FAKE_KGSL_DUMP=file: write every submitted command buffer, and the buffers it calls, as hex words.
// One line per buffer: "IB ctx ts depth gpuaddr words: w0 w1 ...". Read with scripts/pm4.py.
// One line per block of memory that a command points at:
//   "ST ctx ts block units 0xaddr: words"   CP_LOAD_STATE4 from memory (constants or a program)
//   "SH ctx ts reg 0 0xaddr: words"         the program at SP_VS_OBJ_START (e5ac) or SP_FS_OBJ_START (e5c3),
//                                           written to the end of its allocation or 16K words
static void dumpMem(FILE *f,const char *tag,unsigned ctx,unsigned ts,unsigned a,unsigned b,uint64_t addr,uint64_t words) {
    struct Mem *m=byGpu(addr);
    if(m&&addr+words*4>m->gpuaddr+m->size) words=(m->gpuaddr+m->size-addr)/4;      // clamp to the allocation
    if(!m||!words) { fprintf(f,"%s %u %u %u %u 0x%llx: unmapped\n",tag,ctx,ts,a,b,(unsigned long long)addr); return; }
    uint32_t *w=malloc(words*4); if(!w) return;
    const uint32_t *src=m->imported&&m->cpu?(const uint32_t*)((char*)m->cpu+(addr-m->gpuaddr)):NULL;
    if(src) memcpy(w,src,words*4); else if(pread(backing,w,words*4,(off_t)(m->boff+(addr-m->gpuaddr)))!=(ssize_t)(words*4)) { free(w); return; }
    fprintf(f,"%s %u %u %u %u 0x%llx:",tag,ctx,ts,a,b,(unsigned long long)addr);
    for(uint64_t i=0;i<words;++i) fprintf(f," %x",w[i]);
    fputc('\n',f); fflush(f); free(w);
}
static void dumpIb(unsigned ctx,unsigned ts,int depth,uint64_t addr,uint64_t words) {
    static FILE *f; static int tried;
    if(!tried) { tried=1; const char *e=getenv("FAKE_KGSL_DUMP"); if(e&&*e) f=fopen(e,"a"); }
    if(!f||depth>4||!words||words>(1u<<22)) return;
    struct Mem *m=byGpu(addr); if(!m||addr+words*4>m->gpuaddr+m->size) { fprintf(f,"IB %u %u %d 0x%llx %llu: unmapped\n",ctx,ts,depth,(unsigned long long)addr,(unsigned long long)words); return; }
    uint32_t *w=malloc(words*4); if(!w) return;
    const uint32_t *src=m->imported&&m->cpu?(const uint32_t*)((char*)m->cpu+(addr-m->gpuaddr)):NULL;
    if(src) memcpy(w,src,words*4); else if(pread(backing,w,words*4,(off_t)(m->boff+(addr-m->gpuaddr)))!=(ssize_t)(words*4)) { free(w); return; }
    fprintf(f,"IB %u %u %d 0x%llx %llu:",ctx,ts,depth,(unsigned long long)addr,(unsigned long long)words);
    for(uint64_t i=0;i<words;++i) fprintf(f," %x",w[i]);
    fputc('\n',f); fflush(f);
    for(uint64_t i=0;i<words;) {            // follow CP_INDIRECT_BUFFER (type 7, opcode 0x3f: lo, hi, words)
        uint32_t h=w[i]; uint64_t n=1;
        if((h>>28)==7) {
            n=1+(h&0x7fff); unsigned op=(h>>16)&0x7f;
            if(op==0x3f&&i+3<words) dumpIb(ctx,ts,depth+1,w[i+1]|((uint64_t)w[i+2]<<32),w[i+3]&0xfffff);
            // CP_SET_DRAW_STATE: triples of (words | flags, lo, hi); bits 17 and 18 disable a group.
            if(op==0x43) for(uint64_t k=i+1;k+2<i+n&&k+2<words;k+=3)
                if((w[k]&0xffff)&&!(w[k]&0x60000)) dumpIb(ctx,ts,depth+1,w[k+1]|((uint64_t)w[k+2]<<32),w[k]&0xffff);
            // CP_LOAD_STATE4 from memory: write the shader or constants it points at.
            if(op==0x30&&i+3<words&&((w[i+1]>>16)&3)==2) dumpMem(f,"ST",ctx,ts,(w[i+1]>>18)&0xf,w[i+1]>>22,(w[i+2]&~3u)|((uint64_t)w[i+3]<<32),(uint64_t)(w[i+1]>>22)*4);
        }
        else if((h>>28)==4) {
            n=1+(h&0x7f); unsigned reg=(h>>8)&0x3ffff;
            for(uint64_t k=1;k+1<n&&i+k+1<words;++k) if(reg+k-1==0xe5ac||reg+k-1==0xe5c3)
                dumpMem(f,"SH",ctx,ts,reg+(unsigned)k-1,0,(w[i+k]&~0x1fu)|((uint64_t)w[i+k+1]<<32),16384);
        }
        i+=n;
    }
    free(w);
}
static void giveGpu(struct Mem *m){ if(!m->gpuaddr){ m->gpuaddr=nextGpu; nextGpu+=m->size+0x10000; } }

// ---- contexts and timestamps
#define MAXCTX 256
static struct { int live; unsigned ts; unsigned flags; } ctxs[MAXCTX];
static unsigned globalTs;
static unsigned nextSync=1;

static int nullFd(int kind) {
    int fd=(int)rawOpenat(AT_FDCWD,"/dev/null",O_RDWR|O_CLOEXEC,0);
    if(fd>=0&&fd<MAXFD) fdkind[fd]=kind;
    return fd;
}
static void retire(unsigned ctx,unsigned ts) {
    globalTs=ts;
    if(memstore) {
        // struct kgsl_devmemstore: soptimestamp, sbz, eoptimestamp, sbz2, preempted, sbz3, ref_wait_ts, sbz4, current_context, sbz5
        uint32_t *g=memstore, *c=memstore+ (ctx<700?ctx:0)*10;
        g[0]=g[2]=ts; g[8]=ctx; c[0]=c[2]=ts; c[8]=ctx;
    }
}

static int getprop(struct kgsl_device_getproperty *p) {
    void *v=p->value; size_t n=p->sizebytes;
    switch(p->type) {
    case KGSL_PROP_DEVICE_INFO: { struct kgsl_devinfo d; if(n!=sizeof d) return -EINVAL; memset(&d,0,sizeof d);
        d.device_id=1; d.chip_id=chip; d.mmu_enabled=1; d.gmem_gpubaseaddr=0; d.gpu_id=0; d.gmem_sizebytes=0x100000;
        memcpy(v,&d,sizeof d); return 0; }
    case KGSL_PROP_DEVICE_SHADOW: { struct kgsl_shadowprop s; if(n!=sizeof s) return -EINVAL; memset(&s,0,sizeof s);
        s.gpuaddr=MEMSTORE_GPU; s.size=MEMSTORE_SIZE; s.flags=KGSL_FLAGS_INITIALIZED|KGSL_FLAGS_PER_CONTEXT_TIMESTAMPS;
        memcpy(v,&s,sizeof s); return 0; }
    case KGSL_PROP_MMU_ENABLE: { int x=1; if(n<sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_INTERRUPT_WAITS: { int x=1; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_VERSION: { struct kgsl_version x={3,14,3,1}; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_GPU_RESET_STAT: { unsigned x=0; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_UCHE_GMEM_VADDR: { uint64_t x=0x100000; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_SP_GENERIC_MEM: { struct kgsl_sp_generic_mem x; if(n!=sizeof x) return -EINVAL; memset(&x,0,sizeof x);
        x.local=0x200000; x.pvt=0x200000+0x10000; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_UCODE_VERSION: { struct kgsl_ucode_version x; if(n!=sizeof x) return -EINVAL; x.pfp=0x005ff110; x.pm4=0x005fb040; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_GPMU_VERSION: { struct kgsl_gpmu_version x; if(n!=sizeof x) return -EINVAL; x.major=1; x.minor=0; x.features=0; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_HIGHEST_BANK_BIT: { unsigned x=15; if(n<sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_DEVICE_BITNESS: { unsigned x=48; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_DEVICE_QDSS_STM: { struct kgsl_qdss_stm_prop x={0,0}; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_DEVICE_QTIMER: { struct kgsl_qtimer_prop x={0,0}; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_IB_TIMEOUT: { unsigned x=2000; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_SECURE_BUFFER_ALIGNMENT: { unsigned x=0x1000; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    case KGSL_PROP_SECURE_CTXT_SUPPORT: { unsigned x=0; if(n!=sizeof x) return -EINVAL; memcpy(v,&x,sizeof x); return 0; }
    }
    return -EINVAL;
}

static int kgslIoctl(int fd,unsigned long cmd,void *arg,char *detail,size_t dn) {
    (void)fd; detail[0]=0;
    switch(cmd) {
    case IOCTL_KGSL_DEVICE_GETPROPERTY: { struct kgsl_device_getproperty *p=arg; int r=getprop(p);
        uint32_t w0=0; if(!r&&p->sizebytes>=4) memcpy(&w0,p->value,4);
        snprintf(detail,dn,"type=0x%x size=%zu first_word=0x%x",p->type,(size_t)p->sizebytes,w0); return r; }
    case IOCTL_KGSL_SETPROPERTY: { struct kgsl_device_getproperty *p=arg; snprintf(detail,dn,"type=0x%x size=%zu",p->type,(size_t)p->sizebytes); return 0; }
    case IOCTL_KGSL_DRAWCTXT_CREATE: { struct kgsl_drawctxt_create *p=arg;
        for(unsigned i=1;i<MAXCTX;++i) if(!ctxs[i].live) { ctxs[i].live=1; ctxs[i].ts=0; ctxs[i].flags=p->flags; p->drawctxt_id=i;
            snprintf(detail,dn,"flags=0x%x -> id=%u",p->flags,i); return 0; }
        return -ENOSPC; }
    case IOCTL_KGSL_DRAWCTXT_DESTROY: { struct kgsl_drawctxt_destroy *p=arg; if(p->drawctxt_id<MAXCTX) ctxs[p->drawctxt_id].live=0;
        snprintf(detail,dn,"id=%u",p->drawctxt_id); return 0; }
    case IOCTL_KGSL_GPUOBJ_ALLOC: { struct kgsl_gpuobj_alloc *p=arg; if(!p->size) { snprintf(detail,dn,"size=0x0 flags=0x%llx (the kernel refuses a size of zero)",(unsigned long long)p->flags); return -EINVAL; }
        struct Mem *m=newMem(p->size,p->flags); if(!m) return -ENOMEM;
        m->cpumap=!!(p->flags&KGSL_MEMFLAGS_USE_CPU_MAP); if(!m->cpumap) giveGpu(m);
        p->id=m->id; p->mmapsize=m->size; p->size=m->size; p->va_len=m->size;
        snprintf(detail,dn,"size=0x%llx flags=0x%llx -> id=%u gpuaddr=0x%llx",(unsigned long long)m->size,(unsigned long long)p->flags,m->id,(unsigned long long)m->gpuaddr); return 0; }
    case IOCTL_KGSL_GPUMEM_ALLOC_ID: { struct kgsl_gpumem_alloc_id *p=arg; if(!p->size) { snprintf(detail,dn,"size=0x0 flags=0x%llx (the kernel refuses a size of zero)",(unsigned long long)p->flags); return -EINVAL; }
        struct Mem *m=newMem(p->size,p->flags); if(!m) return -ENOMEM;
        m->cpumap=!!(p->flags&KGSL_MEMFLAGS_USE_CPU_MAP); if(!m->cpumap) giveGpu(m);
        p->id=m->id; p->mmapsize=m->size; p->size=m->size; p->gpuaddr=m->gpuaddr;
        snprintf(detail,dn,"size=0x%llx flags=0x%x -> id=%u gpuaddr=0x%llx",(unsigned long long)m->size,p->flags,m->id,(unsigned long long)m->gpuaddr); return 0; }
    case IOCTL_KGSL_GPUMEM_ALLOC: { struct kgsl_gpumem_alloc *p=arg; if(!p->size) { snprintf(detail,dn,"size=0x0 flags=0x%llx (the kernel refuses a size of zero)",(unsigned long long)p->flags); return -EINVAL; }
        struct Mem *m=newMem(p->size,p->flags); if(!m) return -ENOMEM;
        giveGpu(m); p->gpuaddr=m->gpuaddr; p->size=m->size;
        snprintf(detail,dn,"size=0x%llx flags=0x%x -> gpuaddr=0x%llx",(unsigned long long)m->size,p->flags,(unsigned long long)m->gpuaddr); return 0; }
    case IOCTL_KGSL_GPUOBJ_INFO: { struct kgsl_gpuobj_info *p=arg; struct Mem *m=byId(p->id); if(!m) return -EINVAL;
        p->gpuaddr=m->gpuaddr; p->flags=m->flags; p->size=m->size; p->va_len=m->size; p->va_addr=(uint64_t)(uintptr_t)m->cpu;
        snprintf(detail,dn,"id=%u -> gpuaddr=0x%llx size=0x%llx",m->id,(unsigned long long)m->gpuaddr,(unsigned long long)m->size); return 0; }
    case IOCTL_KGSL_GPUMEM_GET_INFO: { struct kgsl_gpumem_get_info *p=arg; struct Mem *m=p->id?byId(p->id):byGpu(p->gpuaddr); if(!m) return -EINVAL;
        p->gpuaddr=m->gpuaddr; p->id=m->id; p->flags=(unsigned)m->flags; p->size=m->size; p->mmapsize=m->size; p->useraddr=(unsigned long)m->cpu;
        snprintf(detail,dn,"id=%u -> gpuaddr=0x%llx size=0x%llx",m->id,(unsigned long long)m->gpuaddr,(unsigned long long)m->size); return 0; }
    case IOCTL_KGSL_GPUOBJ_FREE: { struct kgsl_gpuobj_free *p=arg; struct Mem *m=byId(p->id); snprintf(detail,dn,"id=%u flags=0x%llx",p->id,(unsigned long long)p->flags); if(!m) return -EINVAL; dropMem(m); return 0; }
    case IOCTL_KGSL_GPUMEM_FREE_ID: { struct kgsl_gpumem_free_id *p=arg; struct Mem *m=byId(p->id); snprintf(detail,dn,"id=%u",p->id); if(!m) return -EINVAL; dropMem(m); return 0; }
    case IOCTL_KGSL_SHAREDMEM_FREE: { struct kgsl_sharedmem_free *p=arg; struct Mem *m=byGpu(p->gpuaddr); snprintf(detail,dn,"gpuaddr=0x%lx",p->gpuaddr); if(!m) return -EINVAL; dropMem(m); return 0; }
    case IOCTL_KGSL_GPUOBJ_SET_INFO: { struct kgsl_gpuobj_set_info *p=arg; snprintf(detail,dn,"id=%u",p->id); return 0; }
    case IOCTL_KGSL_GPUOBJ_SYNC: case IOCTL_KGSL_GPUMEM_SYNC_CACHE: case IOCTL_KGSL_GPUMEM_SYNC_CACHE_BULK: case IOCTL_KGSL_SHAREDMEM_FLUSH_CACHE: return 0;
    case IOCTL_KGSL_MAP_USER_MEM: { struct kgsl_map_user_mem *p=arg; struct Mem *m=newMem(p->len,p->flags); if(!m) return -ENOMEM;
        m->cpu=(void*)p->hostptr; m->imported=1; if(p->flags&KGSL_MEMFLAGS_USE_CPU_MAP) m->gpuaddr=p->hostptr; else giveGpu(m); p->gpuaddr=m->gpuaddr;
        snprintf(detail,dn,"fd=%d len=0x%zx hostptr=0x%lx memtype=%d flags=0x%x -> id=%u gpuaddr=0x%lx",p->fd,p->len,p->hostptr,(int)p->memtype,p->flags,m->id,p->gpuaddr); return 0; }
    case IOCTL_KGSL_GPUOBJ_IMPORT: { struct kgsl_gpuobj_import *p=arg; uint64_t len=0x1000,va=0;
        if(p->type==KGSL_USER_MEM_TYPE_ADDR&&p->priv_len>=sizeof(struct kgsl_gpuobj_import_useraddr)) { struct kgsl_gpuobj_import_useraddr *u=(void*)(uintptr_t)p->priv; va=u->virtaddr; }
        struct Mem *m=newMem(len,p->flags); if(!m) return -ENOMEM; m->cpu=(void*)(uintptr_t)va; m->imported=1;
        if((p->flags&KGSL_MEMFLAGS_USE_CPU_MAP)&&va) m->gpuaddr=va; else giveGpu(m); p->id=m->id;
        snprintf(detail,dn,"type=%u flags=0x%llx -> id=%u gpuaddr=0x%llx",p->type,(unsigned long long)p->flags,m->id,(unsigned long long)m->gpuaddr); return 0; }
    case IOCTL_KGSL_GPU_COMMAND: { struct kgsl_gpu_command *p=arg; unsigned c=p->context_id<MAXCTX?p->context_id:0;
        if(!(p->flags&KGSL_CMDBATCH_SYNC)||p->numcmds) { if(p->flags&KGSL_CONTEXT_USER_GENERATED_TS) ctxs[c].ts=p->timestamp; else p->timestamp=++ctxs[c].ts; retire(c,ctxs[c].ts); }
        // As the kernel does: entries are sizeof(struct kgsl_command_object) apart whatever cmdsize says.
        // libgsl passes the size of the whole list there once a submission has more than one entry.
        uint64_t ibsz=0; for(unsigned i=0;i<p->numcmds;++i){ struct kgsl_command_object *o=(void*)(uintptr_t)(p->cmdlist+(uint64_t)i*sizeof *o); ibsz+=o->size; }
        for(unsigned i=0;i<p->numcmds;++i){ struct kgsl_command_object *o=(void*)(uintptr_t)(p->cmdlist+(uint64_t)i*sizeof *o); dumpIb(p->context_id,p->timestamp,0,o->gpuaddr,o->size/4); }
        snprintf(detail,dn,"ctx=%u flags=0x%llx numcmds=%u ib_bytes=%llu numobjs=%u numsyncs=%u -> ts=%u (retired at once)",p->context_id,(unsigned long long)p->flags,p->numcmds,(unsigned long long)ibsz,p->numobjs,p->numsyncs,p->timestamp); return 0; }
    case IOCTL_KGSL_SUBMIT_COMMANDS: { struct kgsl_submit_commands *p=arg; unsigned c=p->context_id<MAXCTX?p->context_id:0;
        if(p->flags&KGSL_CONTEXT_USER_GENERATED_TS) ctxs[c].ts=p->timestamp; else p->timestamp=++ctxs[c].ts; retire(c,ctxs[c].ts);
        snprintf(detail,dn,"ctx=%u flags=0x%x numcmds=%u numsyncs=%u -> ts=%u",p->context_id,p->flags,p->numcmds,p->numsyncs,p->timestamp); return 0; }
    case IOCTL_KGSL_RINGBUFFER_ISSUEIBCMDS: { struct kgsl_ringbuffer_issueibcmds *p=arg; unsigned c=p->drawctxt_id<MAXCTX?p->drawctxt_id:0;
        if(p->flags&KGSL_CONTEXT_USER_GENERATED_TS) ctxs[c].ts=p->timestamp; else p->timestamp=++ctxs[c].ts; retire(c,ctxs[c].ts);
        snprintf(detail,dn,"ctx=%u flags=0x%x numibs=%u -> ts=%u",p->drawctxt_id,p->flags,p->numibs,p->timestamp); return 0; }
    case IOCTL_KGSL_CMDSTREAM_READTIMESTAMP: case IOCTL_KGSL_CMDSTREAM_READTIMESTAMP_OLD: { struct kgsl_cmdstream_readtimestamp *p=arg; p->timestamp=globalTs;
        snprintf(detail,dn,"type=%u -> ts=%u",p->type,p->timestamp); return 0; }
    case IOCTL_KGSL_CMDSTREAM_READTIMESTAMP_CTXTID: { struct kgsl_cmdstream_readtimestamp_ctxtid *p=arg; p->timestamp=p->context_id<MAXCTX?ctxs[p->context_id].ts:globalTs;
        snprintf(detail,dn,"ctx=%u type=%u -> ts=%u",p->context_id,p->type,p->timestamp); return 0; }
    case IOCTL_KGSL_DEVICE_WAITTIMESTAMP: { struct kgsl_device_waittimestamp *p=arg; snprintf(detail,dn,"ts=%u timeout=%u",p->timestamp,p->timeout); return 0; }
    case IOCTL_KGSL_DEVICE_WAITTIMESTAMP_CTXTID: { struct kgsl_device_waittimestamp_ctxtid *p=arg; snprintf(detail,dn,"ctx=%u ts=%u timeout=%u",p->context_id,p->timestamp,p->timeout); return 0; }
    case IOCTL_KGSL_CMDSTREAM_FREEMEMONTIMESTAMP: { struct kgsl_cmdstream_freememontimestamp *p=arg; struct Mem *m=byGpu(p->gpuaddr); if(m) dropMem(m); snprintf(detail,dn,"gpuaddr=0x%lx",p->gpuaddr); return 0; }
    case IOCTL_KGSL_CMDSTREAM_FREEMEMONTIMESTAMP_CTXTID: { struct kgsl_cmdstream_freememontimestamp_ctxtid *p=arg; struct Mem *m=byGpu(p->gpuaddr); if(m) dropMem(m); snprintf(detail,dn,"gpuaddr=0x%lx",p->gpuaddr); return 0; }
    case IOCTL_KGSL_TIMESTAMP_EVENT: case IOCTL_KGSL_TIMESTAMP_EVENT_OLD: { struct kgsl_timestamp_event *p=arg;
        if(p->type==KGSL_TIMESTAMP_EVENT_FENCE&&p->priv&&p->len>=sizeof(int)) { int f=nullFd(FD_FENCE); memcpy(p->priv,&f,sizeof f);
            snprintf(detail,dn,"fence ctx=%u ts=%u -> fd=%d (already signalled)",p->context_id,p->timestamp,f); return f<0?-ENFILE:0; }
        snprintf(detail,dn,"type=%d",p->type); return 0; }
    case IOCTL_KGSL_SYNCSOURCE_CREATE: { struct kgsl_syncsource_create *p=arg; p->id=nextSync++; snprintf(detail,dn,"-> id=%u",p->id); return 0; }
    case IOCTL_KGSL_SYNCSOURCE_DESTROY: return 0;
    case IOCTL_KGSL_SYNCSOURCE_CREATE_FENCE: { struct kgsl_syncsource_create_fence *p=arg; p->fence_fd=nullFd(FD_FENCE); snprintf(detail,dn,"id=%u -> fd=%d",p->id,p->fence_fd); return p->fence_fd<0?-ENFILE:0; }
    case IOCTL_KGSL_SYNCSOURCE_SIGNAL_FENCE: return 0;
    case IOCTL_KGSL_PERFCOUNTER_GET: { struct kgsl_perfcounter_get *p=arg; p->offset=0x3a0; p->offset_hi=0x3a1; snprintf(detail,dn,"group=%u countable=%u",p->groupid,p->countable); return 0; }
    case IOCTL_KGSL_PERFCOUNTER_PUT: return 0;
    case IOCTL_KGSL_PERFCOUNTER_QUERY: { struct kgsl_perfcounter_query *p=arg; p->max_counters=0; return 0; }
    case IOCTL_KGSL_PERFCOUNTER_READ: { struct kgsl_perfcounter_read *p=arg; for(unsigned i=0;i<p->count;++i) p->reads[i].value=0; return 0; }
    case IOCTL_KGSL_PREEMPTIONCOUNTER_QUERY: return -EOPNOTSUPP;
    case IOCTL_KGSL_SPARSE_PHYS_ALLOC: case IOCTL_KGSL_SPARSE_PHYS_FREE: case IOCTL_KGSL_SPARSE_VIRT_ALLOC: case IOCTL_KGSL_SPARSE_VIRT_FREE:
    case IOCTL_KGSL_SPARSE_BIND: case IOCTL_KGSL_GPU_SPARSE_COMMAND: return -ENOTSUP;   // as the real kernel: sparse is switched off
    }
    snprintf(detail,dn,"UNHANDLED");
    return -ENOTTY;
}

// ---- interposed libc entry points
static int isKgslPath(const char *p){ return p && !strcmp(p,"/dev/kgsl-3d0"); }
static int openCommon(int dfd,const char *path,int flags,int mode) {
    init();
    if(isKgslPath(path)) {
        pthread_mutex_lock(&lock); needBacking(); int fd=nullFd(FD_KGSL); pthread_mutex_unlock(&lock);
        say("open %s -> fd %d (fake device, chip 0x%08x)",path,fd,chip);
        return fd;
    }
    if(path && !strcmp(path,"/dev/ion")) {      // libgsl refuses to start without it; no ION ioctl is answered
        int fd=nullFd(FD_ION); say("open %s -> fd %d (placeholder)",path,fd); return fd;
    }
    // FAKE_KGSL_DATA=DIR: the files the driver reads and writes under /data/vendor/gpu and
    // /data/misc/gpu (its settings file, the shader compiler's log) live in DIR instead.
    const char *data=getenv("FAKE_KGSL_DATA"); char redirected[512];
    if(data && path && (!strncmp(path,"/data/vendor/gpu/",17)||!strncmp(path,"/data/misc/gpu/",15))) {
        snprintf(redirected,sizeof redirected,"%s/%s",data,strrchr(path,'/')+1);
        long r=rawOpenat(AT_FDCWD,redirected,flags,mode);
        say("open %s flags=0x%x -> %ld (in FAKE_KGSL_DATA)",path,flags,r);
        return (int)r;
    }
    long r=rawOpenat(dfd,path,flags,mode);
    if(path && (!strncmp(path,"/dev/",5)||!strncmp(path,"/sys/",5)||!strncmp(path,"/data/",6)||!strncmp(path,"/vendor/",8)||!strncmp(path,"/proc/",6)))
        say("open %s flags=0x%x -> %ld%s",path,flags,r,r<0?" (not provided)":"");
    return (int)r;
}
int open(const char *path,int flags,...) { int mode=0; if(flags&(O_CREAT|O_TMPFILE)){ va_list a; va_start(a,flags); mode=va_arg(a,int); va_end(a);} return openCommon(AT_FDCWD,path,flags,mode); }
int open64(const char *path,int flags,...) { int mode=0; if(flags&(O_CREAT|O_TMPFILE)){ va_list a; va_start(a,flags); mode=va_arg(a,int); va_end(a);} return openCommon(AT_FDCWD,path,flags,mode); }
int __open_2(const char *path,int flags) { return openCommon(AT_FDCWD,path,flags,0); }
int openat(int dfd,const char *path,int flags,...) { int mode=0; if(flags&(O_CREAT|O_TMPFILE)){ va_list a; va_start(a,flags); mode=va_arg(a,int); va_end(a);} return openCommon(dfd,path,flags,mode); }
int __openat_2(int dfd,const char *path,int flags) { return openCommon(dfd,path,flags,0); }

int close(int fd) {
    if(fd>=0&&fd<MAXFD&&fdkind[fd]) { if(fdkind[fd]==FD_KGSL) say("close fd %d (fake device)",fd); fdkind[fd]=FD_NONE; }
    return (int)syscall(__NR_close,fd);
}

int ioctl(int fd,int req,...) {
    va_list a; va_start(a,req); void *arg=va_arg(a,void*); va_end(a);
    unsigned long cmd=(unsigned int)req;
    if(fd>=0&&fd<MAXFD&&fdkind[fd]==FD_KGSL) {
        char detail[400];
        pthread_mutex_lock(&lock);
        int r=kgslIoctl(fd,cmd,arg,detail,sizeof detail);
        pthread_mutex_unlock(&lock);
        say("ioctl 0x%08lx %s %s -> %d",cmd,nameOf(cmd),detail,r);
        if(r<0) { errno=-r; return -1; }
        return r;
    }
    if(fd>=0&&fd<MAXFD&&fdkind[fd]==FD_ION) { say("ioctl 0x%08lx on ion fd %d -> ENOTTY (ION is not emulated)",cmd,fd); errno=ENOTTY; return -1; }
    if(fd>=0&&fd<MAXFD&&fdkind[fd]==FD_FENCE) { say("ioctl 0x%08lx on fence fd %d -> 0",cmd,fd); return 0; }
    return (int)syscall(__NR_ioctl,fd,cmd,arg);
}

static void *mmapCommon(void *addr,size_t len,int prot,int flags,int fd,off_t off) {
    if(fd>=0&&fd<MAXFD&&fdkind[fd]==FD_KGSL) {
        pthread_mutex_lock(&lock);
        void *r; struct Mem *m=NULL;
        if((uint64_t)off==MEMSTORE_GPU) { r=rawMmap(addr,len,prot,MAP_SHARED,backing,memstoreBoff); say("mmap memstore len=0x%zx -> %p",len,r); }
        else {
            m=byId((unsigned)((uint64_t)off>>12)); if(!m) m=byGpu((uint64_t)off);
            if(!m) { pthread_mutex_unlock(&lock); say("mmap off=0x%llx len=0x%zx -> EINVAL (no such object)",(unsigned long long)off,len); errno=EINVAL; return MAP_FAILED; }
            r=rawMmap(addr,len,prot,MAP_SHARED|(flags&MAP_FIXED),backing,m->boff);
            if(r!=MAP_FAILED) { m->cpu=r; if(m->cpumap||!m->gpuaddr) m->gpuaddr=(uint64_t)(uintptr_t)r; }
            say("mmap id=%u len=0x%zx prot=%d -> %p gpuaddr=0x%llx%s",m->id,len,prot,r,(unsigned long long)m->gpuaddr,m->cpumap?" (gpuaddr = cpu address)":"");
        }
        pthread_mutex_unlock(&lock);
        return r;
    }
    return rawMmap(addr,len,prot,flags,fd,off);
}
void *mmap(void *addr,size_t len,int prot,int flags,int fd,off_t off) { return mmapCommon(addr,len,prot,flags,fd,off); }
void *mmap64(void *addr,size_t len,int prot,int flags,int fd,off64_t off) { return mmapCommon(addr,len,prot,flags,fd,(off_t)off); }

// ---- optional fault report (FAKE_KGSL_BACKTRACE=1): when the program installs a SIGSEGV handler,
// log the faulting pc, a few registers and the frame-pointer chain as module+offset, then hand over
// to the program's own handler.
#include <dlfcn.h>
#include <signal.h>
#include <ucontext.h>
static void (*userSegv)(int,siginfo_t *,void *);
static char mapsBuf[1<<17];
static void where(uintptr_t pc,char *out,size_t n) {
    snprintf(out,n,"0x%lx",(unsigned long)pc);
    for(char *l=mapsBuf;l&&*l;) {
        char *e=strchr(l,'\n'); unsigned long lo,hi,fo; char perm[8],path[200]=""; char save=0; if(e){save=*e;*e=0;}
        int k=sscanf(l,"%lx-%lx %7s %lx %*s %*s %199s",&lo,&hi,perm,&fo,path);
        if(e)*e=save;
        if(k>=4&&pc>=lo&&pc<hi) { const char *s=strrchr(path,'/'); snprintf(out,n,"%s+0x%lx",s?s+1:path,(unsigned long)(pc-lo+fo)); return; }
        l=e?e+1:NULL;
    }
}
static void segv(int sig,siginfo_t *si,void *ucv) {
    ucontext_t *uc=ucv; uintptr_t pc=uc->uc_mcontext.pc, fp=uc->uc_mcontext.regs[29], sp=uc->uc_mcontext.sp;
    int fd=(int)rawOpenat(AT_FDCWD,"/proc/self/maps",O_RDONLY,0);
    if(fd>=0) { size_t n=0; ssize_t r; while(n<sizeof mapsBuf-1&&(r=read(fd,mapsBuf+n,sizeof mapsBuf-1-n))>0) n+=r; mapsBuf[n]=0; syscall(__NR_close,fd); }
    char w[240],line[1500]; where(pc,w,sizeof w);
    int n=snprintf(line,sizeof line,"SIGNAL %d addr=0x%lx pc=%s x8=0x%llx x9=0x%llx x19=0x%llx x22=0x%llx x26=0x%llx frames:",sig,(unsigned long)(uintptr_t)si->si_addr,w,
        (unsigned long long)uc->uc_mcontext.regs[8],(unsigned long long)uc->uc_mcontext.regs[9],(unsigned long long)uc->uc_mcontext.regs[19],
        (unsigned long long)uc->uc_mcontext.regs[22],(unsigned long long)uc->uc_mcontext.regs[26]);
    for(int i=0;i<10&&fp&&!(fp&7)&&fp>=sp&&fp-sp<(64u<<20);++i) {
        uintptr_t *f=(uintptr_t *)fp; where(f[1]-4,w,sizeof w);
        n+=snprintf(line+n,sizeof line-n," %s",w); if(n>(int)sizeof line-260) break;
        if(f[0]<=fp) break; fp=f[0];
    }
    say("%s",line);
    if(userSegv) userSegv(sig,si,ucv); else _exit(139);
}
int sigaction(int sig,const struct sigaction *act,struct sigaction *old) {
    static int (*real)(int,const struct sigaction *,struct sigaction *); static int on=-1;
    if(!real) real=dlsym(RTLD_NEXT,"sigaction");
    if(on<0) { const char *e=getenv("FAKE_KGSL_BACKTRACE"); on=e&&*e&&*e!='0'; }
    if(on && sig==SIGSEGV && act && (act->sa_flags&SA_SIGINFO)) {
        struct sigaction mine=*act; userSegv=act->sa_sigaction; mine.sa_sigaction=segv; mine.sa_flags&=~SA_RESETHAND;
        return real(sig,&mine,old);
    }
    return real(sig,act,old);
}
