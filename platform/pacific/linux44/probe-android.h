// SPDX-License-Identifier: GPL-2.0-only
// Android userspace prerequisites. All state is local to this RAM boot.
#pragma once
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <linux/android/binder.h>
#include <linux/ashmem.h>
#include <linux/bpf.h>
#include <linux/memfd.h>

static int android_misc(const char *name, dev_t *id)
{
    char path[80];
    snprintf(path,sizeof(path),"/sys/class/misc/%s/dev",name);
    FILE *f=fopen(path,"r");
    if (!f) return -errno;
    unsigned maj=0,min=0;
    int n=fscanf(f,"%u:%u",&maj,&min);
    fclose(f);
    if (n!=2 || maj!=10 || min>1048575) return -ENODEV;
    *id=makedev(maj,min);
    snprintf(path,sizeof(path),"/dev/%s",name);
    if (mknod(path,S_IFCHR|0600,*id)) return -errno;
    int fd=open(path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    return fd<0 ? -errno : fd;
}

static int android_binder(const char *name,dev_t *id)
{
    int fd=android_misc(name,id);
    if (fd<0) return fd;
    struct binder_version v={0};
    int rc=ioctl(fd,BINDER_VERSION,&v) ? -errno : 0;
    if (!rc && v.protocol_version!=BINDER_CURRENT_PROTOCOL_VERSION) rc=-EPROTO;
    if (!rc) {
        size_t bytes=1024*1024-2*4096;
        void *mem=mmap(NULL,bytes,PROT_READ,MAP_PRIVATE|MAP_NORESERVE,fd,0);
        if (mem==MAP_FAILED || munmap(mem,bytes)) rc=-errno;
    }
    close(fd);
    report("android %s protocol=%d mapping=%d",name,v.protocol_version,rc);
    return rc;
}

static int android_memory(bool legacy)
{
    dev_t unused;
    int fd=legacy ? android_misc("ashmem",&unused) :
        (int)syscall(SYS_memfd_create,"pacific",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if (fd<0) return legacy ? fd : -errno;
    const size_t bytes=4096;
    int rc=legacy ? ioctl(fd,ASHMEM_SET_SIZE,bytes) : ftruncate(fd,bytes);
    if (rc) rc=-errno;
    else {
        void *a=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        void *b=mmap(NULL,bytes,PROT_READ,MAP_SHARED,fd,0);
        if (a==MAP_FAILED || b==MAP_FAILED) rc=-errno;
        else {
            *(volatile uint32_t *)a=0x4452414d;
            if (*(volatile uint32_t *)b!=0x4452414d) rc=-EIO;
        }
        if (a!=MAP_FAILED) munmap(a,bytes);
        if (b!=MAP_FAILED) munmap(b,bytes);
    }
    close(fd);
    return rc;
}

// Exercise only a private single-element data map. No BPF program or pin.
static int android_array(void)
{
    union bpf_attr attr={.map_type=BPF_MAP_TYPE_ARRAY,.key_size=4,
                         .value_size=4,.max_entries=1};
    int fd=syscall(SYS_bpf,BPF_MAP_CREATE,&attr,sizeof(attr));
    if (fd<0) return -errno;
    uint32_t key=0,value=0x530;
    memset(&attr,0,sizeof(attr));
    attr.map_fd=fd;
    attr.key=(uintptr_t)&key;
    attr.value=(uintptr_t)&value;
    int rc=syscall(SYS_bpf,BPF_MAP_UPDATE_ELEM,&attr,sizeof(attr)) ? -errno : 0;
    value=0;
    if (!rc && syscall(SYS_bpf,BPF_MAP_LOOKUP_ELEM,&attr,sizeof(attr))) rc=-errno;
    if (!rc && value!=0x530) rc=-EIO;
    close(fd);
    return rc;
}

static void probe_android(void)
{
    const char *names[]={"binder","hwbinder","vndbinder"};
    dev_t ids[3]={0};
    int failed=0;
    for (int i=0;i<3;i++) {
        int rc=android_binder(names[i],ids+i);
        if (rc) { report("android %s rc=%d",names[i],rc); failed=1; }
    }
    int distinct=ids[0] && ids[1] && ids[2] && ids[0]!=ids[1] &&
                 ids[0]!=ids[2] && ids[1]!=ids[2];
    int legacy=android_memory(true),memfd=android_memory(false),array=android_array();
    report("android distinct=%d ashmem=%d memfd=%d bpf_array=%d",distinct,legacy,memfd,array);
    report("android psi_memory=%d loop_control=%d device_mapper=%d",
           !access("/proc/pressure/memory",F_OK),!access("/sys/class/misc/loop-control/dev",F_OK),
           !access("/sys/class/misc/device-mapper/dev",F_OK));
    if (failed || !distinct || legacy || memfd || array) _exit(1);
}
