#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static inline uint32_t rol(uint32_t x,int n){n&=31;return n?((x<<n)|(x>>(32-n))):x;}
static uint32_t hs(const char*s,uint32_t x){for(;*s;s++){x=((uint32_t)(unsigned char)*s)^rol(x,5);}return x;}
int main(int argc,char**argv){
  int maxn=atoi(argv[1]);
  static char *tok[70000];int nt=0;static char buf[1<<12];
  FILE*f=fopen(argv[2],"r");char line[128];
  while(fgets(line,sizeof line,f)){line[strcspn(line,"\r\n")]=0;if(*line)tok[nt++]=strdup(line);}
  uint32_t T[64];int ntg=0;for(int i=3;i<argc;i++)T[ntg++]=strtoul(argv[i],0,16);
  const char*seps[]={"","_","."};
  for(int si=0;si<3;si++){const char*sep=seps[si];int idx[6];
   for(int n=1;n<=maxn;n++){
    for(int i=0;i<n;i++)idx[i]=0;uint32_t pre[7];pre[0]=0;int lvl=0;
    while(1){
      for(int l=lvl;l<n;l++){uint32_t x=pre[l];if(l>0)x=hs(sep,x);pre[l+1]=hs(tok[idx[l]],x);}
      uint32_t x=pre[n];
      for(int t=0;t<ntg;t++)if(T[t]==x){buf[0]=0;for(int l=0;l<n;l++){if(l)strcat(buf,sep);strcat(buf,tok[idx[l]]);}printf("HIT %08x '%s'\n",x,buf);}
      int l=n-1;while(l>=0&&++idx[l]==nt){idx[l]=0;l--;}
      if(l<0)break;lvl=l;
    }
   }
  }
  return 0;}
