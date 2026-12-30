// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include <errno.h>
#define S(name) fprintf(stderr,"[stub] %s called\n",name)
void AHardwareBuffer_acquire(void *b){(void)b;S("AHardwareBuffer_acquire");}
void AHardwareBuffer_release(void *b){(void)b;S("AHardwareBuffer_release");}
int AHardwareBuffer_allocate(const void *d,void **o){(void)d;S("AHardwareBuffer_allocate"); if(o)*o=0; return -ENOMEM;}
void AHardwareBuffer_describe(const void *b,void *d){(void)b;(void)d;S("AHardwareBuffer_describe");}
const void *AHardwareBuffer_getNativeHandle(const void *b){(void)b;S("AHardwareBuffer_getNativeHandle");return 0;}
