// Root-only diagnostics for Pacific (Linux 3.18, KGSL ABI 0x09, A530).
// KGSL counters are GPU-wide. perf_event_open counters cover the XR thread.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <string.h>
struct request { uint32_t group, id, offset, high, pad; };
struct release { uint32_t group, id, pad[2]; };
struct sample { uint32_t group, id; uint64_t value; };
struct batch { struct sample *reads; uint32_t count, pad[2]; };
#define GET _IOWR(9,0x38,struct request)
#define PUT _IOW(9,0x39,struct release)
#define READ _IOWR(9,0x3b,struct batch)
#define NUM(x) (sizeof(x)/sizeof((x)[0]))
// Freedreno a5xx.xml, ms msm_kgsl.h groups UCHE, TP and SP.
static const struct {unsigned g,id;const char *name;} gpu[]={
 {9,6,"tp_l1_requests"},{9,7,"tp_l1_misses"},{10,0,"sp_busy_cycles"},
 {10,4,"sp_stall_tp"},{10,38,"fs_texture"},{10,41,"fs_full_alu"},
 {10,42,"fs_half_alu"},{10,52,"ic_l1_requests"},{10,53,"ic_l1_misses"},{8,4,"uche_tp_beats"}
};
static const struct {unsigned type,config;const char *name;} cpu[]={
 {PERF_TYPE_HARDWARE,PERF_COUNT_HW_CPU_CYCLES,"cycles"},
 {PERF_TYPE_HARDWARE,PERF_COUNT_HW_INSTRUCTIONS,"instructions"},
 {PERF_TYPE_HARDWARE,PERF_COUNT_HW_BRANCH_MISSES,"branch_misses"},
 {PERF_TYPE_HW_CACHE,PERF_COUNT_HW_CACHE_L1D | PERF_COUNT_HW_CACHE_OP_READ<<8 |
   PERF_COUNT_HW_CACHE_RESULT_MISS<<16,"l1d_refills"},
 {PERF_TYPE_HARDWARE,PERF_COUNT_HW_BRANCH_INSTRUCTIONS,"branches"}
};
static double now(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec+ts.tv_nsec*1e-9;}
int main(int argc,char **argv){
 if(argc!=3||atoi(argv[1])<1||atoi(argv[2])<1||atoi(argv[2])>180)return 2;
 int tid=atoi(argv[1]), seconds=atoi(argv[2]);
 int fd=open("/dev/kgsl-3d0",O_RDWR|O_CLOEXEC);
 if(fd<0)perror("kgsl");
 struct sample values[NUM(gpu)]={0};
 struct batch b={.reads=values};
 const char *names[NUM(gpu)];
 for(size_t i=0;fd>=0 && i<NUM(gpu);i++){
  struct request q={gpu[i].g,gpu[i].id,0,0,0};
  if(ioctl(fd,GET,&q)){perror(gpu[i].name);continue;}
  names[b.count]=gpu[i].name;
  values[b.count++]=(struct sample){q.group,q.id,0};
 }
 int counters[NUM(cpu)];
 for(size_t i=0;i<NUM(cpu);i++){
  struct perf_event_attr attr={.size=sizeof attr,.type=cpu[i].type,.config=cpu[i].config,
   .exclude_kernel=1,.exclude_hv=1,.read_format=PERF_FORMAT_TOTAL_TIME_ENABLED|PERF_FORMAT_TOTAL_TIME_RUNNING};
  counters[i]=syscall(__NR_perf_event_open,&attr,tid,-1,-1,PERF_FLAG_FD_CLOEXEC);
  if(counters[i]<0)perror(cpu[i].name);
 }
 double start=now();
 uint64_t prev[NUM(gpu)]={0},sum[NUM(gpu)]={0};int valid=1;
 for(int step=0;step<=seconds;step++){
  if(step)sleep(1);
  if(b.count && ioctl(fd,READ,&b)){perror("KGSL read");valid=0;break;}
  for(unsigned i=0;i<b.count;i++){
   if(step)sum[i]+=values[i].value-prev[i];
   prev[i]=values[i].value;
  }
 }
 printf("start=%.6f duration=%.6f tid=%d\n",start,now()-start,tid);
 for(size_t i=0;i<NUM(cpu);i++){
  int c=counters[i];if(c<0)continue;
  uint64_t r[3]={0};
  if(read(c,r,sizeof r)==sizeof r && r[2] && r[1])
   printf("cpu.%s=%.0f active=%.4f\n",cpu[i].name,r[0]*((double)r[1]/r[2]),(double)r[2]/r[1]);
  else fprintf(stderr,"unavailable %s\n",cpu[i].name);
  close(c);
 }
 for(unsigned i=0;i<b.count;i++){
  if(valid)printf("gpu.%s=%llu\n",names[i],(unsigned long long)sum[i]);
  struct release q={values[i].group,values[i].id,{0,0}};
  if(ioctl(fd,PUT,&q))perror("release");
 }
 if(fd>=0)close(fd);
 return 0;
}
