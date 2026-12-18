#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise production dispatch logic with host memory parcels and no Android connection."""
import subprocess
import tempfile
from pathlib import Path

source=Path('ram-vold.c').read_text()
source=source[source.index('#define READ'):source.index('int main(void)')]

fake=r'''
#include "transactions.h"
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/types.h>
#define PROP_VALUE_MAX 92
static const char *crypto="";
static int __system_property_get(const char *name,char *result) {
    assert(!strcmp(name,"ro.crypto.state"));
    strcpy(result,crypto);
    return strlen(result);
}
#define LOG(...) do {} while (0)
typedef int binder_status_t,AIBinder,AIBinder_Class,AStatus;
typedef unsigned transaction_code_t;
typedef struct { int pos, n, fields[64]; } AParcel;
enum { STATUS_OK=0,TMPFS_MAGIC=1, STATUS_BAD_TYPE=-42, STATUS_BAD_VALUE=-22,
       STATUS_UNKNOWN_TRANSACTION=-45, STATUS_PERMISSION_DENIED=-1, FLAG_ONEWAY=1 };
struct stat { int st_mode,st_uid,st_dev; };
struct statfs { int f_type,f_blocks,f_bsize; };
#define S_ISDIR(x) ((x)==1)
#define S_IWOTH 2
static int wrong, fs_type=TMPFS_MAGIC, uid=1000, calls;
int lstat(const char *p,struct stat *s) {
    *s=(struct stat){1,1000,wrong && !strcmp(p,"/data/user/0") ? 2 : 1}; return 0;
}
int statfs(const char *p,struct statfs *s) {
    *s=(struct statfs){fs_type,65536,4096}; return 0;
}
static int status;
AStatus* AStatus_newOk(void) { status=0; return &status; }
AStatus* AStatus_fromServiceSpecificError(int code) { status=code; return &status; }
void AStatus_delete(AStatus *s) {}
int AParcel_writeInt32(AParcel *p,int n) { assert(p->n<64); p->fields[p->n++]=n; return 0; }
int AParcel_writeInt64(AParcel *p,int64_t n) { return AParcel_writeInt32(p,n); }
int AParcel_writeBool(AParcel *p,bool b) { return AParcel_writeInt32(p,b); }
int AParcel_writeInt32Array(AParcel *p,int32_t *arr,int n) {
    AParcel_writeInt32(p,n);for(int i=0;i<n;i++)AParcel_writeInt32(p,arr[i]);return 0;
}
int AParcel_writeStatusHeader(AParcel *p,AStatus *s) { return AParcel_writeInt32(p,*s); }
int AParcel_getDataPosition(const AParcel *p) { return p->pos; }
int AParcel_getDataSize(const AParcel *p) { return p->n; }
int AParcel_readInt32(const AParcel *p,int *n) {
    if(p->pos>=p->n) return STATUS_BAD_VALUE;
    *n=p->fields[((AParcel*)p)->pos++];return 0;
}
int AParcel_readString(const AParcel *p, void *s, bool (*cb)(void*,int32_t,char**)) {
    int n; char *buf;
    if(AParcel_readInt32(p,&n)||!cb(s,n,n==-1 ? NULL : &buf))return STATUS_BAD_VALUE;
    if(n>0){memset(buf,'a',n);buf[n-1]=0;}return 0;
}
int AParcel_readBool(const AParcel *p,bool *b) { int n=0;int r=AParcel_readInt32(p,&n);*b=n;return r; }
int AParcel_readStrongBinder(const AParcel *p,AIBinder **b){ *b=&calls;return 0; }
void AIBinder_decStrong(AIBinder *b){}
bool AIBinder_associateClass(AIBinder *b,AIBinder_Class *c){return true;}
int AIBinder_prepareTransaction(AIBinder *b,AParcel **p){*p=calloc(1,sizeof(AParcel));return 0;}
int AIBinder_transact(AIBinder *b,int tx,AParcel **p,AParcel **r,int flags) {
    assert(tx==2 && flags==1 && (*p)->fields[0]==-EOPNOTSUPP && (*p)->fields[1]==0);
    calls++; return 0;
}
void AParcel_delete(AParcel *p){free(p);}
int AIBinder_getCallingUid(void){return uid;}
'''
checks=r'''
static AParcel out;
static int call(int op,AParcel p) {
    memset(&out,0,sizeof(out));
    int rc=transact(NULL,op,&p,&out);
    if(rc)return rc;
    assert(out.n>0);return out.fields[0];
}
#define DO(op,...) call(V_##op,(AParcel){.n=sizeof((int[]){__VA_ARGS__})/sizeof(int),.fields={__VA_ARGS__}})
int main(void) {
    struct text name={.bytes="other"};
    char *slot=name.bytes;
    assert(receive_text(&name,-1,NULL) && !name.bytes[0]);
    assert(receive_text(&name,-1,&slot) && !slot);
    assert(!receive_text(NULL,-1,NULL));
    assert(!receive_text(&name,1,NULL));
    assert(!receive_text(&name,257,&slot));
    ram=1;
    assert(DO(monitor)==0);
    assert(DO(setUserKeyProtection,0)==0);
    crypto="unencrypted";
    assert(DO(setUserKeyProtection,0)==0);
    assert(DO(setUserKeyProtection,1)==EOPNOTSUPP);
    crypto="encrypted";
    assert(DO(setUserKeyProtection,0)==EOPNOTSUPP);
    crypto="";
    assert(DO(getUnlockedUsers)==0 && out.n==3 && out.fields[1]==1 && out.fields[2]==0);
    assert(DO(getStorageSize)==0 && out.fields[1]==268435456);
    assert(DO(needsCheckpoint)==0 && !out.fields[1]);
    assert(DO(supportsBlockCheckpoint)==0 && !out.fields[1]);
    assert(DO(onUserAdded,0,0,-1)==0 && DO(onUserStarted,0)==0 && started);
    assert(DO(onUserAdded,1,1,-1)==EINVAL);
    assert(DO(prepareUserStorage,-1,0,0,3)==0 && DO(prepareUserStorage,2,0,0,3)==EINVAL);
    assert(DO(addAppIds,1,10,1,10031)==0 && apps.n==1 && apps.ids[0]==10031);
    assert(DO(addSandboxIds,1,10031,1,8)==0 && sandboxes.n==1 && sandboxes.ids[0]==10031);
    assert(DO(addAppIds,2,3,3,1,10032)==STATUS_BAD_VALUE && apps.n==1);
    assert(DO(addAppIds,0x40000000)==STATUS_BAD_VALUE && DO(addSandboxIds,-5)==STATUS_BAD_VALUE);
    assert(DO(fstrim,0)==0 && calls==1 && DO(runIdleMaint,1)==0 && calls==2);
    assert(DO(shutdown)==0 && DO(onUserStarted,0)==ESHUTDOWN);
    stopped=false; wrong=1;
    assert(DO(monitor)==ENODEV && DO(prepareUserStorage,-1,0,0,2)==ENODEV);
    wrong=0;fs_type=2;
    assert(DO(monitor)==ENODEV && DO(getStorageSize)==ENODEV);
    assert(DO(setUserKeyProtection,0)==EOPNOTSUPP);
    assert(DO(commitChanges)==ENODEV);
    fs_type=1;
    assert(DO(mount)==EOPNOTSUPP && DO(partition)==EOPNOTSUPP && DO(bindMount)==EOPNOTSUPP);
    assert(DO(restoreCheckpoint)==EOPNOTSUPP && DO(commitChanges)==0);
    assert(DO(destroyUserStorage)==EOPNOTSUPP && DO(markBootAttempt)==EOPNOTSUPP);
    uid=2000;
    for (int i=1;i<=76;i++) assert(call(i,(AParcel){0})==STATUS_PERMISSION_DENIED);
    puts("host dispatch checks passed");
}
'''
with tempfile.TemporaryDirectory(dir=".") as td:
    exe=Path(td)/"test"
    subprocess.run(["clang","-std=gnu11","-O2","-I.","-x","c","-","-o",exe],
                   input=(fake+source+checks).encode(),check=True)
    subprocess.run([exe],check=True)
