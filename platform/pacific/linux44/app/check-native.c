// SPDX-License-Identifier: GPL-2.0-only
// A fresh process prevents the three same-SONAME libraries aliasing.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int symbol(void *handle,const char *name,const char *library)
{
    dlerror();
    void *entry=dlsym(handle,name);
    Dl_info info={0};
    const char *error=dlerror();
    if (error || !entry || !dladdr(entry,&info) || !info.dli_fname ||
        strcmp(info.dli_fname,library)) {
        fprintf(stderr,"pacific-native could not resolve %s in the expected library\n",name);
        return -1;
    }
    printf("pacific-native resolved %s\n",name);
    return 0;
}

int main(int argc,char **argv)
{
    if (getuid()!=2000 || geteuid()!=2000 || sizeof(void*)!=8 ||
        (argc!=3 && argc!=4)) return 1;
    void *handle=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);
    if (!handle) {
        fprintf(stderr,"pacific-native dlopen error %s\n",dlerror());
        return 2;
    }
    int rc=symbol(handle,"ANativeActivity_onCreate",argv[1]) ||
           symbol(handle,"xrGetInstanceProcAddr",argv[2]) ||
           (argc==4 && symbol(handle,"vkGetInstanceProcAddr",argv[3]));
    if (dlclose(handle)) return 4;
    return rc ? 3 : 0;
}
