// SPDX-License-Identifier: GPL-2.0-only
// Included only in the opt-in arm64 lab probe, after ring_copy.
// Never serialize virtual addresses, memory contents or paths from procfs.
struct site_sample {
    struct perf_event_header h;
    uint64_t ip;
    uint32_t pid,tid;
    uint64_t ns,addr;
    uint32_t cpu,reserved;
    uint64_t abi,lr;
};
_Static_assert(sizeof(struct site_sample)==64,"arm64 perf sample with x30");

// Only known library names and their bounded executable file offsets can
// reach the log. A device mapping's pgoff can itself contain an address.
static const char *const modules[]={
    "unknown","libc.so","vulkan.msm8996.so","libprism.so","libpacificxr.so",
    "libGLESv2_adreno.so","libEGL_adreno.so","libart.so","libvulkan.so",
    "libopenxr_loader.so","libandroid_runtime.so","libGLESv2.so","linker64",
    "libstagefright.so","libstagefright_foundation.so","libart-compiler.so","libmedia.so"
};
enum area_kind { AREA_UNKNOWN, AREA_KGSL, AREA_ANON, AREA_FILE, AREA_DMABUF };
static const char *const areas[]={"unknown","kgsl-3d0","anon","file","dmabuf"};
struct region {
    uint64_t begin,end,off;
    unsigned module,area;
};
struct location { unsigned module; uint32_t offset; };
struct attribution { struct location pc,lr; unsigned area; };
static struct attribution sites[MAX_FAULTS];
static struct region regions[8192];
static unsigned nregions;

static void site_maps(FILE *in){
    char line[1024];
    while(nregions<N(regions)&&fgets(line,sizeof line,in)){
        if(!strchr(line,'\n')){
            int c;
            do c=fgetc(in);while(c!='\n'&&c!=EOF);
            continue;
        }
        char perms[5]={0};
        int start=0;
        struct region r={0};
        if(sscanf(line,"%"SCNx64"-%"SCNx64" %4s %"SCNx64" %*s %*s %n",
                  &r.begin,&r.end,perms,&r.off,&start)!=4||start<=0)continue;
        if(r.begin>=r.end||(nregions&&r.begin<regions[nregions-1].end))continue;
        char *path=line+start;
        path[strcspn(path,"\n")]=0;
        if(!*path||*path=='[')r.area=AREA_ANON;
        else if(!strcmp(path,"/dev/kgsl-3d0"))r.area=AREA_KGSL;
        else if(!strcmp(path,"anon_inode:dmabuf"))r.area=AREA_DMABUF;
        else if(*path=='/'){
            r.area=AREA_FILE;
            if(perms[2]=='x'){
                const char *base=strrchr(path,'/')+1;
                for(unsigned i=1;i<N(modules);++i)
                    if(!strcmp(base,modules[i])){r.module=i;break;}
            }
        }
        regions[nregions++]=r;
    }
}
static void site_snapshot(int pid){
    char path[64];
    nregions=0;
    app_pid=(unsigned)pid;
    snprintf(path,sizeof path,"/proc/%d/maps",pid);
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return;
    FILE *in=fdopen(fd,"r");
    if(!in){close(fd);return;}
    site_maps(in);
    fclose(in);
}
static const struct region *mapping(uint64_t addr){
    unsigned lo=0,hi=nregions;
    while(lo<hi){
        unsigned m=lo+(hi-lo)/2;
        const struct region *r=&regions[m];
        if(addr<r->begin)hi=m;
        else if(addr>=r->end)lo=m+1;
        else return r;
    }
    return NULL;
}
static struct location locate_code(uint64_t addr){
    const struct region *r=mapping(addr);
    if(!r||!r->module||r->off>UINT32_MAX||addr-r->begin>UINT32_MAX-r->off)
        return (struct location){0};
    return (struct location){r->module,(uint32_t)(r->off+(addr-r->begin))};
}
static int decode_site(size_t bytes,const uint8_t *data,uint64_t pos,size_t size,
                       struct fault *out,struct attribution *site){
    // REGS_USER has only the ABI word if no register frame was available.
    struct site_sample s={0};
    if(size!=sizeof s&&size!=sizeof s-sizeof s.lr)return 0;
    ring_copy(bytes,&s,data,pos,size);
    if(s.pid!=app_pid||s.abi>PERF_SAMPLE_REGS_ABI_64||
       ((s.abi==PERF_SAMPLE_REGS_ABI_NONE)!=(size<sizeof s)))return 0;
    *out=(struct fault){.h=s.h,.pid=s.pid,.tid=s.tid,.ns=s.ns,.cpu=s.cpu};
    *site=(struct attribution){0};
    if((s.h.misc&PERF_RECORD_MISC_CPUMODE_MASK)==PERF_RECORD_MISC_USER){
        site->pc=locate_code(s.ip);
        if(s.abi==PERF_SAMPLE_REGS_ABI_64)site->lr=locate_code(s.lr);
        const struct region *r=mapping(s.addr);
        if(r)site->area=r->area;
    }
    return 1;
}
static void print_location(const char *key,struct location site){
    printf(" %s=%s",key,modules[site.module]);
    if(site.module)printf("+%"PRIx32,site.offset);
}
static void report_site(unsigned i){
    print_location("pc",sites[i].pc);
    print_location("lr",sites[i].lr);
    printf(" area=%s",areas[sites[i].area]);
}
