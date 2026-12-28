// SPDX-License-Identifier: Apache-2.0
#include <stdio.h>
#include <dlfcn.h>
int main(int c,char**v){ printf("hello from bionic, argc=%d\n",c); if(c>1){ void*h=dlopen(v[1],RTLD_NOW); printf("dlopen %s -> %p %s\n",v[1],h,h?"":dlerror()); } return 0; }
