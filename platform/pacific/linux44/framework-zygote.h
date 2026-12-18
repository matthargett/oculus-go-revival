// SPDX-License-Identifier: GPL-2.0-only
// Boot only signed ARM64 code under the private framework root.
// Do not consume an uploaded script, dex, library or app as a privileged UID.
#include <sys/socket.h>
#include <sys/un.h>
static int inherited_socket(const char *name,int type,int mode) {
    struct sockaddr_un a={.sun_family=AF_UNIX};
    int fd=socket(AF_UNIX,type,0);
    check(fd>=0);
    snprintf(a.sun_path,sizeof(a.sun_path),"/dev/socket/%s",name);
    check(!bind(fd,(struct sockaddr*)&a,sizeof(a)));
    check(!chown(a.sun_path,0,1000) && !chmod(a.sun_path,mode));
    if(type==SOCK_STREAM) check(!listen(fd,8));
    char env[64],text[16];
    snprintf(env,sizeof(env),"ANDROID_SOCKET_%s",name);
    snprintf(text,sizeof(text),"%d",fd);
    setenv(env,text,1);
    return fd;
}
static void private_dir(const char* path,int mode,int uid,int gid) {
    check(!mkdir(path,mode) || errno==EEXIST);
    check(!chown(path,uid,gid) && !chmod(path,mode));
}
static void android_env(void) {
    clearenv();
    setenv("PATH","/system/bin:/apex/com.android.art/bin",1);
    setenv("ANDROID_ROOT","/system",1);
    setenv("ANDROID_DATA","/data",1);
    setenv("ANDROID_STORAGE","/storage",1);
    setenv("ANDROID_ART_ROOT","/apex/com.android.art",1);
    setenv("ANDROID_RUNTIME_ROOT","/apex/com.android.runtime",1);
    setenv("ANDROID_I18N_ROOT","/apex/com.android.i18n",1);
    setenv("ANDROID_TZDATA_ROOT","/apex/com.android.tzdata",1);
    setenv("ANDROID_CONSCRYPT_ROOT","/apex/com.android.conscrypt",1);
    setenv("ANDROID_BOOTLOGO","0",1);
}
static void trusted_classpath(void) {
    const char *out="/data/system/environ/classpath";
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        execl("/apex/com.android.sdkext/bin/derive_classpath","derive_classpath",out,(char*)NULL);
        _exit(126);
    }
    int st=0;
    check(waitpid(p,&st,0)==p && st==0);
    int fd=open(out,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    struct stat info;
    check(fd>=0 && !fstat(fd,&info) && info.st_size==3615);
    digest(fd,3615,"0984711529ea9b82a4b0d4a444b92027f85daef02e48950aca2c9a1bc2327c90");
    FILE *f=fdopen(fd,"r");
    char line[4096];
    int count=0;
    check(f);
    while(fgets(line,sizeof(line),f)) {
        check(!strncmp(line,"export ",7));
        char *key=line+7,*value=strchr(key,' ');
        check(value);
        *value++=0;
        value[strcspn(value,"\n")]=0;
        check(!setenv(key,value,1));
        count++;
    }
    fclose(f);
    check(count==4);
}
static void launch_zygote(void) {
    android_env();
    check(!mount("tmpfs","/mnt","tmpfs",MS_NOSUID|MS_NODEV|MS_NOEXEC,"mode=0755,size=8m"));
    private_dir("/mnt/user",0755,0,0);
    private_dir("/mnt/expand",0755,0,0);
    private_dir("/data/misc/profiles",0771,1000,1000);
    private_dir("/data/misc/profiles/cur",0711,1000,1000);
    private_dir("/data/misc/profiles/ref",0771,1000,1000);
    private_dir("/data/system_ce",0770,1000,1000);
    private_dir("/data/system_de",0770,1000,1000);
    private_dir("/data/system_ce/0",0770,1000,1000);
    private_dir("/data/system_de/0",0770,1000,1000);
    private_dir("/data/user",0711,1000,1000);
    private_dir("/data/user_de",0711,1000,1000);
    private_dir("/data/app",0771,1000,1000);
    private_dir("/data/system",0755,0,0);
    private_dir("/data/system/environ",0700,0,0);
    private_dir("/data/dalvik-cache",0771,0,0);
    private_dir("/data/dalvik-cache/arm64",0711,0,0);
    private_dir("/data/resource-cache",0771,1000,1000);
    private_dir("/data/misc/zygote",0700,0,0);
    private_dir("/data/system/dropbox",0700,1000,1000);
    private_dir("/data/misc/apexdata",0755,0,0);
    private_dir("/data/misc/apexdata/com.android.art",0755,0,0);
    trusted_classpath();
    private_dir("/data/system",0770,1000,1000);
    int out=open("/data/local/tmp/fw-start",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    check(out>=0 && !fchown(out,2000,2000));
    // Capture Android init diagnostics on the private /dev/socket/logdw.
    int rx=inherited_socket("logdw",SOCK_DGRAM|SOCK_CLOEXEC,0666);
    pid_t logger=fork();
    check(logger>=0);
    if (!logger) {
        if(setgroups(0,NULL) || setgid(2000) || setuid(2000)) _exit(9);
        for(int i=3;i<1024;i++)if(i!=out && i!=rx)close(i);
        char b[4097];
        int total=0;
        while(total<512*1024) {
            int n=read(rx,b,sizeof(b)-1);
            if(n<0)_exit(0);
            if(n<14 || b[0]==2 || b[0]==5 || b[11]<4) continue;
            for(int i=12;i<n;++i) if(!b[i]) b[i]=' ';
            b[n]='\n';
            total+=n;
            if(write(out,b+12,n-11)<0)_exit(0);
        }
        _exit(0);
    }
    close(rx);
    close(out);
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        int z=inherited_socket("zygote",SOCK_STREAM,0660);
        int u=inherited_socket("usap_pool_primary",SOCK_STREAM,0660);
        int in=open("/dev/null",O_RDWR);
        for (int i=0;i<3;++i) check(dup2(in,i)==i);
        for (int i=3;i<1024;i++) if(i!=z && i!=u)close(i);
        execl("/system/bin/app_process64","app_process64","-Xzygote","-Xnoimage-dex2oat",
              "-Ximage:/data/dalvik-cache/boot.art","/system/bin","--zygote","--start-system-server",
              "--socket-name=zygote",(char*)NULL);
        _exit(127);
    }
    logmsg("zygote pid=%d\n",p);
}
