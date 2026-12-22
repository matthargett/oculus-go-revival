// SPDX-License-Identifier: GPL-2.0-only
// Read-only, one-file backing for the storage-free activity test.
// The host supplies raw chunks only. The RAM build pins every chunk digest.
#include <linux/fuse.h>
#include <poll.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <time.h>
#include "framework-blocks.h"

#define HOST_ROOT "/mnt/pacific-backing"
#define HOST_FILE "image"
#define HOST_SOCKET "pacific-backing"
#define HOST_CACHE 16

// Android NDK headers are newer than Pacific 4.4. Keep the negotiated
// FUSE 7.23 reply length even if newer headers append fields.
#define HOST_INIT_BYTES 64
_Static_assert(sizeof(struct fuse_init_out)>=HOST_INIT_BYTES &&
               offsetof(struct fuse_init_out,time_gran)==24 &&
               sizeof(struct fuse_in_header)==40 && sizeof(struct fuse_entry_out)==128 &&
               sizeof(struct fuse_attr_out)==104 && sizeof(struct fuse_read_in)==40 &&
               sizeof(struct fuse_open_out)==16,"incompatible FUSE ABI");
_Static_assert(sizeof(host_digests)/32==(FW_BYTES+HOST_CHUNK-1)/HOST_CHUNK,
               "wrong number of pinned chunks");

static unsigned char *(*host_hash)(const void *,size_t,unsigned char *);
static int64_t host_ms(void) {
    struct timespec t;
    check(!clock_gettime(CLOCK_MONOTONIC,&t));
    return t.tv_sec*1000+t.tv_nsec/1000000;
}
static int host_connect(void) {
    int listener=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    check(listener>=0);
    struct sockaddr_un a={.sun_family=AF_UNIX,.sun_path="\0" HOST_SOCKET};
    check(!bind(listener,(struct sockaddr *)&a,offsetof(struct sockaddr_un,sun_path)+sizeof(HOST_SOCKET)));
    check(!listen(listener,1));
    logmsg("waiting for host backing\n");
    struct pollfd p={.fd=listener,.events=POLLIN};
    check(poll(&p,1,75000)==1);
    int client=accept4(listener,NULL,NULL,SOCK_CLOEXEC);
    check(client>=0);
    close(listener);
    struct ucred peer={0};
    socklen_t size=sizeof(peer);
    check(!getsockopt(client,SOL_SOCKET,SO_PEERCRED,&peer,&size));
    check(peer.uid==2000);
    struct timeval deadline={.tv_sec=5};
    check(!setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,&deadline,sizeof(deadline)));
    check(!setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,&deadline,sizeof(deadline)));
    return client;
}
static void host_read(int host,uint64_t off,size_t bytes,unsigned char *out) {
    static struct {
        uint32_t tag;
        unsigned char data[HOST_CHUNK];
    } cache[HOST_CACHE];
    check(off<=FW_BYTES && bytes<=FW_BYTES-off);
    while(bytes) {
        uint32_t index=off/HOST_CHUNK;
        unsigned slot=index%HOST_CACHE;
        unsigned char *block=cache[slot].data;
        size_t count=FW_BYTES-index*HOST_CHUNK;
        if(count>HOST_CHUNK) count=HOST_CHUNK;
        if(cache[slot].tag!=index+1) {
            // Protocol is little endian on the supported arm64 device.
            check(send(host,&index,sizeof(index),MSG_NOSIGNAL)==sizeof(index));
            size_t n=0;
            int64_t end=host_ms()+5000;
            while(n<count) {
                ssize_t got=recv(host,block+n,count-n,0);
                check(got>0 && host_ms()<=end);
                n+=got;
            }
            unsigned char digest[32];
            check(host_hash(block,count,digest));
            check(!memcmp(digest,host_digests[index],sizeof(digest)));
            cache[slot].tag=index+1;
        }
        size_t in=off%HOST_CHUNK;
        count-=in;
        if(count>bytes) count=bytes;
        memcpy(out,block+in,count);
        out+=count;
        off+=count;
        bytes-=count;
    }
}
static struct fuse_attr host_attr(uint64_t node) {
    return (struct fuse_attr){.ino=node,.mode=node==1?(S_IFDIR|0500):(S_IFREG|0400),
        .nlink=node==1?2:1,.size=node==1?0:FW_BYTES,.blocks=node==1?0:FW_BYTES/512,
        .blksize=4096};
}
static void host_serve(int fd,int host) {
    check(!setgroups(0,NULL) && !setgid(9999) && !setuid(9999));
    check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0) && !prctl(PR_SET_DUMPABLE,0));
    void *lib=dlopen("libcrypto.so",RTLD_NOW|RTLD_LOCAL);
    check(lib);
    host_hash=dlsym(lib,"SHA256");
    check(host_hash);
    // Pacific 4.4 negotiates FUSE 7.23. No writes, direct I/O or directory scans.
    static struct { struct fuse_in_header h; unsigned char body[16384]; } buf;
    static unsigned char data[HOST_CHUNK];
    for(;;) {
        ssize_t n=read(fd,&buf,sizeof(buf));
        if(n<0 && errno==EINTR) continue;
        if(n<0 && errno==ENODEV) _exit(0);
        check(n>=(ssize_t)sizeof(buf.h) && n==buf.h.len);
        size_t len=n-sizeof(buf.h);
        struct fuse_out_header out={.unique=buf.h.unique};
        void *reply=NULL;
        size_t bytes=0;
        struct fuse_init_out init={.major=7,.minor=23,.max_readahead=HOST_CHUNK,
            .flags=FUSE_ASYNC_READ,.max_write=4096,.time_gran=1};
        struct fuse_entry_out entry={.nodeid=2,.generation=1,.entry_valid=600,
            .attr_valid=600,.attr=host_attr(2)};
        struct fuse_attr_out attr={.attr_valid=600,.attr=host_attr(buf.h.nodeid)};
        struct fuse_statfs_out fs={.st={.bsize=4096,.frsize=4096,.blocks=FW_BYTES/4096,
            .files=2,.namelen=255}};
        struct fuse_open_out file={.fh=1,.open_flags=FOPEN_KEEP_CACHE};
        switch(buf.h.opcode) {
        case FUSE_INIT:
            check(len>=16);
            reply=&init; bytes=HOST_INIT_BYTES;
            break;
        case FUSE_STATFS:
            reply=&fs;bytes=sizeof(fs);
            break;
        case FUSE_LOOKUP:
            if(buf.h.nodeid!=1 || len!=sizeof(HOST_FILE) || memcmp(buf.body,HOST_FILE,len))
                out.error=-ENOENT;
            else {reply=&entry;bytes=sizeof(entry);}
            break;
        case FUSE_GETATTR:
            if(buf.h.nodeid!=1 && buf.h.nodeid!=2) out.error=-ENOENT;
            else {reply=&attr;bytes=sizeof(attr);}
            break;
        case FUSE_OPEN: {
            struct fuse_open_in request;
            check(len>=sizeof(request));
            memcpy(&request,buf.body,sizeof(request));
            if(buf.h.nodeid!=2 || (request.flags&O_ACCMODE)!=O_RDONLY) out.error=-EROFS;
            else {reply=&file;bytes=sizeof(file);}
            break;
        }
        case FUSE_READ: {
            struct fuse_read_in request;
            check(len>=sizeof(request));
            memcpy(&request,buf.body,sizeof(request));
            check(buf.h.nodeid==2 && request.fh==1 && request.size<=sizeof(data));
            if(request.offset<FW_BYTES) {
                bytes=FW_BYTES-request.offset;
                if(bytes>request.size) bytes=request.size;
                host_read(host,request.offset,bytes,data);
                reply=data;
            }
            break;
        }
        case FUSE_RELEASE: case FUSE_FLUSH: break;
        case FUSE_BATCH_FORGET: case FUSE_FORGET: continue;
        case FUSE_DESTROY: _exit(0);
        default: out.error=-ENOSYS;
        }
        out.len=sizeof(out)+bytes;
        struct iovec iov[]={{&out,sizeof(out)},{reply,bytes}};
        ssize_t result=writev(fd,iov,bytes?2:1);
        check(result==out.len || (result<0 && errno==ENOENT));
    }
}
static int host_stage(void) {
    check(!mkdir(HOST_ROOT,0700));
    int host=host_connect();
    int fd=open("/dev/fuse",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    check(fd>=0);
    char options[128];
    snprintf(options,sizeof(options),"fd=%d,rootmode=40500,user_id=0,group_id=0,default_permissions,max_read=%d",fd,HOST_CHUNK);
    check(!mount("pacific",HOST_ROOT,"fuse",MS_RDONLY|MS_NODEV|MS_NOSUID|MS_NOEXEC,options));
    pid_t helper=fork();
    check(helper>=0);
    if(!helper){host_serve(fd,host);_exit(1);}
    close(host);close(fd);
    int file=open(HOST_ROOT "/" HOST_FILE,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    check(file>=0 && !fstat(file,&st) && S_ISREG(st.st_mode) && st.st_size==FW_BYTES);
    logmsg("host backing pid=%d bytes=%u\n",helper,FW_BYTES);
    return file;
}
