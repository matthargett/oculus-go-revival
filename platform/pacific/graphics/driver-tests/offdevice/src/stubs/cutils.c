// SPDX-License-Identifier: Apache-2.0
// Stand-in for Android libcutils: properties come from the environment (FAKEPROP_<name with . as _>)
// or defaults; every query is logged when FAKE_LOG is set.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdatomic.h>
static int logOn(void){ static int v=-1; if(v<0){ const char*e=getenv("FAKE_LOG"); v=e&&*e&&*e!='0'; } return v; }
int property_get(const char *key,char *value,const char *def){
    char env[160]="FAKEPROP_"; size_t n=strlen(env);
    for(const char*p=key;*p&&n<sizeof env-1;++p) env[n++]=(*p=='.'||*p=='-')?'_':*p; env[n]=0;
    const char *v=getenv(env); if(!v) v=def;
    if(v){ strncpy(value,v,91); value[91]=0; } else value[0]=0;
    if(logOn()) fprintf(stderr,"[prop] get %s -> \"%s\"%s\n",key,value,getenv(env)?" (env)":"");
    return (int)strlen(value);
}
int8_t property_get_bool(const char *key,int8_t def){
    char b[92]; if(!property_get(key,b,NULL)) return def;
    if(!strcmp(b,"1")||!strcmp(b,"y")||!strcmp(b,"yes")||!strcmp(b,"on")||!strcmp(b,"true")) return 1;
    if(!strcmp(b,"0")||!strcmp(b,"n")||!strcmp(b,"no")||!strcmp(b,"off")||!strcmp(b,"false")) return 0;
    return def;
}
int property_set(const char *key,const char *value){ if(logOn()) fprintf(stderr,"[prop] set %s=%s\n",key,value); return 0; }
int property_list(void (*fn)(const char*,const char*,void*),void *cookie){ (void)fn;(void)cookie; if(logOn()) fprintf(stderr,"[prop] list\n"); return 0; }
atomic_bool atrace_is_ready=1;
uint64_t atrace_enabled_tags=0;
int atrace_marker_fd=-1;
void atrace_setup(void){}
void atrace_begin_body(const char *n){(void)n;}
void atrace_end_body(void){}
void atrace_async_begin_body(const char *n,int32_t c){(void)n;(void)c;}
void atrace_async_end_body(const char *n,int32_t c){(void)n;(void)c;}
void atrace_int_body(const char *n,int32_t v){(void)n;(void)v;}
void atrace_int64_body(const char *n,int64_t v){(void)n;(void)v;}
