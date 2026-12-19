// SPDX-License-Identifier: GPL-2.0-only
// Run one fixed, image-built graphics test. Only the three known RGB payloads
// come from ADB. Never execute a shell command or a writable dex file here.
static void check_stereo(void) {
    private_dir("/data/stereo",0755,0,0);
    private_dir("/data/stereo/results",0755,1003,1003);
    const char *names[]={"vulkan","gles","dawn-gles"};
    const char *hashes[]={
        "9e63edd9fa330bc10ea1ba85d79f5471baaad3642f516eeb9e964b72e7f01dfa",
        "e346c058557582b9f81d4aa904f8b143823651700543ad92f4c6a55b05c51af6",
        "6f9064fdc6d5e1e364cb8ea67e0c6d02546d360ca5d626a05f21982475b4010a",
    };
    for (int i=0;i<3;++i) {
        char path[80];
        snprintf(path,sizeof(path),"/data/local/tmp/%s.ppm",names[i]);
        const size_t size=17+2560*1440*3;
        int fd=stage(path,size,hashes[i]);
        void *bytes=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);
        check(bytes!=MAP_FAILED);
        snprintf(path,sizeof(path),"/data/stereo/%s.ppm",names[i]);
        int out=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
        check(out>=0 && write(out,bytes,size)==(ssize_t)size && !fchmod(out,0444));
        close(out);
        munmap(bytes,size);
        close(fd);
    }
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        if (setgroups(0,NULL) || setgid(1003) || setuid(1003) ||
            prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(121);
        umask(0022);
        int out=open("/data/stereo/results/graphics.log",O_WRONLY|O_CLOEXEC|O_CREAT|O_EXCL|O_NOFOLLOW,0644);
        int in=open("/dev/null",O_RDONLY);
        check(out>=0 && in>=0 && dup2(in,0)==0 && dup2(out,1)==1 && dup2(out,2)==2);
        for(int i=3;i<1024;i++) close(i);
        setenv("CLASSPATH","/linkerconfig/check.dex",1);
        setenv("TMPDIR","/data/stereo/results",1);
        execl("/system/bin/app_process64","app_process64","-Xnoimage-dex2oat",
              "-Ximage:/data/dalvik-cache/boot.art","-Djava.io.tmpdir=/data/stereo/results",
              "/system/bin","PrismGfx",(char*)NULL);
        _exit(127);
    }
    logmsg("graphics diagnostic pid=%d\n",p);
}
