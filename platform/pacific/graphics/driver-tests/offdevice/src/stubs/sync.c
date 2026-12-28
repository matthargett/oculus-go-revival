// SPDX-License-Identifier: Apache-2.0
// Stand-in for Android libsync: fences are always already signalled.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
static int logOn(void){ static int v=-1; if(v<0){ const char*e=getenv("FAKE_LOG"); v=e&&*e&&*e!='0'; } return v; }
int sync_wait(int fd,int timeout){ if(logOn()) fprintf(stderr,"[sync] sync_wait(fd=%d,timeout=%d) -> 0\n",fd,timeout); return 0; }
int sync_merge(const char *name,int fd1,int fd2){ int r=dup(fd1>=0?fd1:fd2); if(logOn()) fprintf(stderr,"[sync] sync_merge(%s,%d,%d) -> %d\n",name,fd1,fd2,r); return r; }
