// SPDX-License-Identifier: BSD-3-Clause
// Read-only. Sample existing CPU accounting without enabling trace events.
#include <stdio.h>
#include <dirent.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <time.h>
#include <sys/resource.h>
static int get(int fd,const char *name,char *out,int size){
 int f=openat(fd,name,O_RDONLY|O_CLOEXEC);
 if(f<0)return 0;
 int n=read(f,out,size-1);
 close(f);
 if(n<=0)return 0;
 out[n]=0;out[strcspn(out,"\n")]=0;
 return 1;
}
static double now(void){
 struct timespec ts;
 clock_gettime(CLOCK_MONOTONIC,&ts);
 return ts.tv_sec+ts.tv_nsec*1.e-9;
}
int main(void){
 setpriority(PRIO_PROCESS,0,10);
 for(int k=0;k<170&&now()<305;k++){
  DIR *all=opendir("/proc");
  if(!all)return 1;
  struct dirent *p,*q;
  double time=now();
  while((p=readdir(all))){
   int pid=atoi(p->d_name);
   if(!pid)continue;
   char path[128],name[128],line[128],stat[128];
   snprintf(path,sizeof path,"%d/cmdline",pid);
   if(!get(dirfd(all),path,name,sizeof name))continue;
   if(!strstr(name,"chromium")&&!strstr(name,"monado")&&!strstr(name,"surfaceflinger")&&!strstr(name,"websamples"))continue;
   snprintf(path,sizeof path,"/proc/%d/task",pid);
   DIR *d=opendir(path);
   if(!d)continue;
   while((q=readdir(d))){
    int tid=atoi(q->d_name);
    if(!tid)continue;
    snprintf(path,sizeof path,"%d/schedstat",tid);
    if(!get(dirfd(d),path,stat,sizeof stat))continue;
    snprintf(path,sizeof path,"%d/comm",tid);
    if(!get(dirfd(d),path,line,sizeof line))continue;
    printf("%.4f %d %d %d %s %s\n",time,pid,tid,getpriority(PRIO_PROCESS,tid),stat,line);
   }
   closedir(d);
  }
  closedir(all);
  fflush(stdout);
  usleep(990000);
 }
}
