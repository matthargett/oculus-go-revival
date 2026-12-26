#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
static inline uint32_t rol(uint32_t x,int n){n&=31;return n?((x<<n)|(x>>(32-n))):x;}
static const char AL[]="abcdefghijklmnopqrstuvwxyz._";
#define NA 28
typedef struct{uint32_t h;uint32_t id;}E;
static int cmp(const void*a,const void*b){uint32_t x=((const E*)a)->h,y=((const E*)b)->h;return x<y?-1:x>y;}
static void dec(uint64_t id,int k,char*out){for(int i=k-1;i>=0;i--){out[i]=AL[id%NA];id/=NA;}out[k]=0;}
int main(int argc,char**argv){
  uint32_t hp=strtoul(argv[1],0,16);int n=atoi(argv[2]);char last=argv[3][0]; // prefix length n incl. final char 'last' ('-' = any)
  int kb=n/2,ka=n-kb; int fb=(last=='-')?kb:kb-1; // free chars in B
  uint64_t nb=1;for(int i=0;i<fb;i++)nb*=NA; E*t=malloc(nb*sizeof(E));char s[32];
  for(uint64_t i=0;i<nb;i++){dec(i,fb,s);if(last!='-'){s[fb]=last;s[fb+1]=0;}uint32_t x=0;for(char*p=s;*p;p++)x=((uint32_t)*p)^rol(x,5);t[i].h=x;t[i].id=i;}
  qsort(t,nb,sizeof(E),cmp);
  uint64_t na=1;for(int i=0;i<ka;i++)na*=NA;char a[32];
  for(uint64_t i=0;i<na;i++){dec(i,ka,a);if(a[0]=='.'||a[0]=='_')continue;uint32_t x=0;for(char*p=a;*p;p++)x=((uint32_t)*p)^rol(x,5);
    uint32_t need=hp^rol(x,5*kb);
    uint64_t lo=0,hi=nb;while(lo<hi){uint64_t m=(lo+hi)/2;if(t[m].h<need)lo=m+1;else hi=m;}
    for(;lo<nb&&t[lo].h==need;lo++){dec(t[lo].id,fb,s);if(last!='-'){s[fb]=last;s[fb+1]=0;}printf("%s%s\n",a,s);}
  }
  return 0;}
