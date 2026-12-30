#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static inline uint32_t rol(uint32_t x,int n){n&=31;return n?((x<<n)|(x>>(32-n))):x;}
static uint32_t hs(const char*s,uint32_t x){for(;*s;s++){x=((uint32_t)(unsigned char)*s)^rol(x,5);}return x;}
static uint32_t S[32];
static int hit(uint32_t x){for(int i=0;i<32;i++)if(S[i]==x)return 1;return 0;}
int main(int argc,char**argv){
  uint32_t T=strtoul(argv[1],0,16);int maxn=atoi(argv[2]);
  for(int i=0;i<32;i++)S[i]=rol(T,i);
  static char *tok[70000];int nt=0;static char buf[1<<16];
  FILE*f=fopen(argv[3],"r");char line[128];
  while(fgets(line,sizeof line,f)){line[strcspn(line,"\r\n")]=0;if(*line)tok[nt++]=strdup(line);}
  const char*seps[]={".","_",""};
  for(int si=0;si<3;si++){const char*sep=seps[si];
   int idx[6];
   for(int n=1;n<=maxn;n++){
    // iterative odometer
    for(int i=0;i<n;i++)idx[i]=0;
    uint32_t pre[7];pre[0]=0;
    int lvl=0;
    while(1){
      // compute hash at level lvl.. n-1
      for(int l=lvl;l<n;l++){uint32_t x=pre[l];if(l>0)x=hs(sep,x);pre[l+1]=hs(tok[idx[l]],x);}
      uint32_t x=pre[n];
      int h0=hit(x),h1=hit(hs(".",x)),h2=hit(hs("_",x));
      if(h0||h1||h2){buf[0]=0;for(int l=0;l<n;l++){if(l)strcat(buf,sep);strcat(buf,tok[idx[l]]);}
        if(h0)printf("HIT '%s'\n",buf);if(h1)printf("HIT '%s.'\n",buf);if(h2)printf("HIT '%s_'\n",buf);}
      int l=n-1;while(l>=0&&++idx[l]==nt){idx[l]=0;l--;}
      if(l<0)break;lvl=l;
    }
   }
  }
  return 0;}
