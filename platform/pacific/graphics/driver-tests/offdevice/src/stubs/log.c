// SPDX-License-Identifier: Apache-2.0
// Stand-in for Android liblog: everything goes to stderr.
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
int __android_log_write(int prio,const char *tag,const char *text){ fprintf(stderr,"[alog %d %s] %s\n",prio,tag?tag:"",text); return 1; }
int __android_log_vprint(int prio,const char *tag,const char *fmt,va_list ap){ fprintf(stderr,"[alog %d %s] ",prio,tag?tag:""); vfprintf(stderr,fmt,ap); fputc('\n',stderr); return 1; }
int __android_log_print(int prio,const char *tag,const char *fmt,...){ va_list ap; va_start(ap,fmt); __android_log_vprint(prio,tag,fmt,ap); va_end(ap); return 1; }
void __android_log_assert(const char *cond,const char *tag,const char *fmt,...){
    fprintf(stderr,"[alog ASSERT %s] %s: ",tag?tag:"",cond?cond:""); if(fmt){ va_list ap; va_start(ap,fmt); vfprintf(stderr,fmt,ap); va_end(ap);} fputc('\n',stderr); abort(); }
