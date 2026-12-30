#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static inline uint32_t rol(uint32_t x,int n){n&=31;return n?((x<<n)|(x>>(32-n))):x;}
static inline uint32_t ror(uint32_t x,int n){n&=31;return n?((x>>n)|(x<<(32-n))):x;}
static uint32_t hs(const char*s,uint32_t x){for(;*s;s++){x=((uint32_t)(unsigned char)*s)^rol(x,5);}return x;}
typedef struct{uint32_t h;uint32_t id;}E;
static int cmp(const void*a,const void*b){uint32_t x=((const E*)a)->h,y=((const E*)b)->h;return x<y?-1:x>y;}
static char *tok[70000];static int len[70000];int nt=0;
int main(int argc,char**argv){
  uint32_t hp=strtoul(argv[1],0,16);const char*sep=argv[3];const char*fin=argv[4]; int slen=strlen(sep);
  FILE*f=fopen(argv[2],"r");char line[128];
  while(fgets(line,sizeof line,f)){line[strcspn(line,"\r\n")]=0;if(*line){tok[nt]=strdup(line);len[nt]=strlen(line);nt++;}}
  // left table: 1 token (id = i | 0xffff<<16 marker) and 2 tokens "a.b"
  uint64_t nl=(uint64_t)nt*nt+nt;E*t=malloc(nl*sizeof(E));uint64_t k=0;
  static uint32_t h1[70000];
  for(int i=0;i<nt;i++){h1[i]=hs(tok[i],0);t[k].h=h1[i];t[k].id=0xffffffffu-i;k++;}
  for(int i=0;i<nt;i++){uint32_t x=hs(sep,h1[i]);for(int j=0;j<nt;j++){t[k].h=hs(tok[j],x);t[k].id=(uint32_t)i*nt+j;k++;}}
  qsort(t,nl,sizeof(E),cmp);
  // right: sep + c [+ sep + d] + fin
  for(int c=0;c<nt;c++){
    uint32_t xc=hs(tok[c],hs(sep,0));int lc=slen+len[c];
    for(int d=-1;d<nt;d++){
      uint32_t x=xc;int l=lc;
      if(d>=0){x=hs(tok[d],hs(sep,x));l+=slen+len[d];}
      x=hs(fin,x);l+=strlen(fin);
      uint32_t need=ror(hp^x,5*l);
      uint64_t lo=0,hi=nl;while(lo<hi){uint64_t m=(lo+hi)/2;if(t[m].h<need)lo=m+1;else hi=m;}
      for(;lo<nl&&t[lo].h==need;lo++){uint32_t id=t[lo].id;
        if(id>0xffffffffu-nt)printf("%s",tok[0xffffffffu-id]);else printf("%s%s%s",tok[id/nt],sep,tok[id%nt]);
        printf("%s%s",sep,tok[c]);if(d>=0)printf("%s%s",sep,tok[d]);printf("%s\n",fin);}
    }
  }
  return 0;}
