// seq.c hash26 vocab maxtok totlen : find token sequences t1.t2...tn. (n<=maxtok) with total length totlen and exact hash
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static inline uint32_t rol(uint32_t x,int n){n&=31;return n?((x<<n)|(x>>(32-n))):x;}
static inline uint32_t ror(uint32_t x,int n){n&=31;return n?((x>>n)|(x<<(32-n))):x;}
static uint32_t hs(const char*s,uint32_t x){for(;*s;s++){x=((uint32_t)(unsigned char)*s)^rol(x,5);}return x;}
static char *tok[4096];static int len[4096];static uint32_t th[4096];int nt=0;
typedef struct{uint32_t h;uint8_t l;uint8_t n;uint16_t a,b,c;}E; // left: up to 3 tokens (each followed by '.')
static int cmp(const void*x,const void*y){const E*a=x,*b=y;if(a->l!=b->l)return a->l<b->l?-1:1;return a->h<b->h?-1:a->h>b->h;}
int main(int argc,char**argv){
  uint32_t hp=strtoul(argv[1],0,16);int maxtok=atoi(argv[3]);int tot=atoi(argv[4]);
  FILE*f=fopen(argv[2],"r");char line[128];
  while(fgets(line,sizeof line,f)){line[strcspn(line,"\r\n")]=0;if(*line){tok[nt]=strdup(line);len[nt]=strlen(line)+1;nt++;}}
  // each token unit = token + '.'
  uint64_t cap=(uint64_t)nt*nt*nt+ (uint64_t)nt*nt+nt+1;E*t=malloc(cap*sizeof(E));uint64_t k=0;
  t[k++]=(E){0,0,0,0,0,0};
  for(int a=0;a<nt;a++){uint32_t ha=hs(".",hs(tok[a],0));if(len[a]<tot)t[k++]=(E){ha,len[a],1,a,0,0};
    for(int b=0;b<nt;b++){int l2=len[a]+len[b];if(l2>=tot)continue;uint32_t hb=hs(".",hs(tok[b],ha));t[k++]=(E){hb,l2,2,a,b,0};
      if(maxtok>=5||maxtok==3)for(int c=0;c<nt;c++){int l3=l2+len[c];if(l3>=tot)continue;t[k++]=(E){hs(".",hs(tok[c],hb)),l3,3,a,b,c};}}}
  qsort(t,k,sizeof(E),cmp);
  // index by length
  static uint64_t st[256],en[256];for(int i=0;i<256;i++){st[i]=en[i]=0;}
  for(uint64_t i=0;i<k;i++){if(i==0||t[i].l!=t[i-1].l)st[t[i].l]=i;en[t[i].l]=i+1;}
  // right: 1 or 2 tokens
  for(int c=0;c<nt;c++){
    for(int d=-1;d<nt;d++){
      int rl=len[c]+(d>=0?len[d]:0);if(rl>tot)continue;int ll=tot-rl;
      uint32_t x=hs(".",hs(tok[c],0));if(d>=0)x=hs(".",hs(tok[d],x));
      uint32_t need=ror(hp^x,5*rl);
      uint64_t lo=st[ll],hi=en[ll];if(lo==hi)continue;uint64_t e=hi;
      while(lo<hi){uint64_t m=(lo+hi)/2;if(t[m].h<need)lo=m+1;else hi=m;}
      for(;lo<e&&t[lo].h==need;lo++){E*p=&t[lo];int n=p->n+1+(d>=0);if(n>maxtok)continue;
        if(p->n>=1)printf("%s.",tok[p->a]);if(p->n>=2)printf("%s.",tok[p->b]);if(p->n>=3)printf("%s.",tok[p->c]);
        printf("%s.",tok[c]);if(d>=0)printf("%s.",tok[d]);printf("\n");}
    }
  }
  return 0;}
