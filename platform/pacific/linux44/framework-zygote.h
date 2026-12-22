// SPDX-License-Identifier: GPL-2.0-only
// Boot only signed ARM64 code under the private framework root.
// Do not consume an uploaded script, dex, library or app as a privileged UID.
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/sysmacros.h>
#include <sys/system_properties.h>
#include <sys/vfs.h>
#include <sys/resource.h>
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
    // StorageManager's unmounted primary fallback passes this value to File().
    // The guest has no /sdcard symlink and no external volume.
    check(!setenv("EXTERNAL_STORAGE","/storage/emulated/0",1));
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
#if TEST_STEREO
#include "stereo.h"
#endif
#include "idmap-bridge.h"
#if TEST_SERVICES
#include "framework-art.h"
#include "framework-memory.h"
#include "framework-net.h"
#include "framework-stats.h"
#if TEST_SOFTWARE_AUDIO
#include "mediasvc.h"
#endif
#endif
#if TEST_ACTIVITIES
#include "framework-mirrors.h"
#if TEST_SOFTWARE_KEYMINT
#include "framework-keystore.h"
#endif
#endif
static void launch_zygote(void) {
    android_env();
    check(!mount("tmpfs","/mnt","tmpfs",MS_NOSUID|MS_NODEV|MS_NOEXEC,"mode=0755,size=8m"));
    private_dir("/mnt/user",0755,0,0);
    private_dir("/mnt/expand",0755,0,0);
    private_dir("/mnt/asec",0755,0,0);
    private_dir("/data/misc/user",0771,0,0);
    private_dir("/data/misc_ce",01771,1000,1000);
    private_dir("/data/misc_de",01771,1000,1000);
    private_dir("/data/misc/profiles",0771,1000,1000);
    private_dir("/data/misc/profiles/cur",0711,1000,1000);
    private_dir("/data/misc/profiles/ref",0771,1000,1000);
    private_dir("/data/system_ce",0770,1000,1000);
    private_dir("/data/system_de",0770,1000,1000);
    private_dir("/data/system_ce/0",0770,1000,1000);
    private_dir("/data/system_de/0",0770,1000,1000);
    private_dir("/data/user",0711,1000,1000);
    private_dir("/data/user_de",0711,1000,1000);
    private_dir("/data/user/0",0771,1000,1000);
    private_dir("/data/user_de/0",0771,1000,1000);
    private_dir("/data/misc_de/0",01771,1000,1000);
    private_dir("/data/misc_ce/0",01771,1000,1000);
    private_dir("/data/misc/profiles/cur/0",0771,1000,1000);
    private_dir("/data/misc_de/0/apexdata",0755,0,0);
    private_dir("/data/misc_ce/0/apexdata",0755,0,0);
    private_dir("/data/misc_de/0/apexdata/com.android.permission",0770,1000,1000);
    private_dir("/data/misc_ce/0/apexdata/com.android.permission",0770,1000,1000);
#if TEST_ACTIVITIES
    app_mirrors();
#else
    check(!symlink("/data/user/0","/data/data"));
#endif
    private_dir("/data/app",0771,1000,1000);
    private_dir("/data/system",0755,0,0);
    private_dir("/data/system/environ",0700,0,0);
    private_dir("/data/dalvik-cache",0771,0,0);
#if TEST_HEALTH
    // The ART daemon has its own UID. Scope its write access to this
    // fresh cache instead of granting DAC override across the guest.
    private_dir("/data/dalvik-cache/arm64",0771,0,1082);
#else
    private_dir("/data/dalvik-cache/arm64",0711,0,0);
#endif
    private_dir("/data/resource-cache",0771,1000,1000);
    private_dir("/data/misc/zygote",0700,0,0);
    private_dir("/data/system/dropbox",0700,1000,1000);
    private_dir("/data/misc/apexdata",0755,0,0);
    private_dir("/data/misc/apexdata/com.android.art",0755,0,0);
    trusted_classpath();
    private_dir("/data/system",0775,1000,1000);
    private_dir("/data/system/users",0775,1000,1000);
    private_dir("/data/anr",0775,1000,1000);
#if TEST_HEALTH
    // A newly-created tmpfs has no disk to trim. A missing marker
    // forces post-OTA maintenance and dereferences the absent IVold.
    // Android advances the clock to this build time later in boot.
    struct statfs datafs;
    check(!statfs("/data/system",&datafs) && datafs.f_type==0x01021994);
    char build[PROP_VALUE_MAX]={0};
    check(__system_property_get("ro.build.date.utc",build)>0 && !strcmp(build,"1710659644"));
    int marker=open("/data/system/last-fstrim",O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    check(marker>=0 && !fchown(marker,1000,1000));
    time_t now=time(NULL);
    if (now<1710659644) now=1710659644;
    struct timespec stamp[2]={{now,0},{now,0}};
    check(!futimens(marker,stamp));
    close(marker);
#endif
    // Match the pinned system init.rc in our anonymous /data mount.
    // RollbackStore enumerates both directories during service start.
    private_dir("/data/rollback",0700,1000,1000);
    private_dir("/data/rollback-history",0700,1000,1000);
    private_dir("/data/rollback-observer",0700,1000,1000);
    private_dir("/data/misc/apexrollback",0700,0,0);
    private_dir("/data/tombstones",0771,1000,1000);
    private_dir("/data/preloads",0775,1000,1000);
    private_dir("/data/app-private",0771,1000,1000);
    private_dir("/data/app-ephemeral",0771,1000,1000);
    private_dir("/data/app-asec",0700,0,0);
    private_dir("/data/app-lib",0771,1000,1000);
    private_dir("/data/backup",0700,1000,1000);
    private_dir("/data/cache",0770,1000,2001);
    private_dir("/data/media",0770,1023,1023);
    private_dir("/data/incremental",0771,1000,1000);
    private_dir("/data/per_boot",0700,1000,1000);
    private_dir("/data/misc/installd",0700,0,0);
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
        while(total<6*1024*1024) {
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
    // The daemon uses KernelLogger. This file is private, never the host kmsg.
    int klog=open("/data/misc/apex-log",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    check(klog>=0 && !fchown(klog,2000,2000));
    close(klog);
    int sink=open("/dev/kmsg",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    check(sink>=0);
    close(sink);
    check(!mount("/data/misc/apex-log","/dev/kmsg",NULL,MS_BIND,0));
    private_dir("/data/apex",0755,0,0);
    private_dir("/data/apex/sessions",0700,0,0);
    private_dir("/data/apex/active",0755,0,0);
    private_dir("/data/apex/backup",0700,0,0);
    private_dir("/data/apex/decompressed",0755,0,0);
    private_dir("/data/apex/hashtree",0700,0,0);
    private_dir("/data/app-staging",0751,1000,1000);
    // Only allocate loop devices for the signed daemon's own APEX mounts.
    // apexd recycles IDs released by the initial 32 read-only APEX mounts.
    // Keep sealed volume IDs 0 and 33 and all physical devices hidden.
    private_dir("/dev/block",0700,0,0);
    check(!mknod("/dev/loop-control",S_IFCHR|0600,makedev(10,237)));
    int ctl=open("/dev/loop-control",O_RDWR|O_CLOEXEC);
    check(ctl>=0);
    for(int id=1;id<66;id++) {
        if (id==33) continue;
        char path[64];
        snprintf(path,sizeof(path),"/dev/block/loop%d",id);
        if (id>=34) check(ioctl(ctl,LOOP_CTL_ADD,id)==id || errno==EEXIST);
        check(!mknod(path,S_IFBLK|0600,makedev(7,id)));
        // apexd treats read_ahead_kb as mandatory. Give it this single
        // queue knob on its own new RAM-only loops. Keep /sys read-only.
        snprintf(path,sizeof(path),"/sys/block/loop%d/queue/read_ahead_kb",id);
        check(!mount(path,path,NULL,MS_BIND,NULL));
        check(!mount(NULL,path,NULL,MS_REMOUNT|MS_BIND|MS_NODEV|MS_NOSUID|MS_NOEXEC,NULL));
    }
    close(ctl);
    start_hal("/system/bin/apexd",0);
    // APEX replacements transiently remove unversioned /apex paths.
    // Loading classes then can strand Zygote with an incomplete boot path.
    char state[PROP_VALUE_MAX]={0};
    for (int i=0;i<260;i++) {
        __system_property_get("apexd.status",state);
        if (!strcmp(state,"activated") || !strcmp(state,"ready")) break;
        usleep(100000);
    }
    check(!strcmp(state,"activated") || !strcmp(state,"ready"));
    char *paths=strdup(getenv("BOOTCLASSPATH"));
    check(paths && *paths);
    char *cursor=paths;
    while(cursor) {
        char *jar=strsep(&cursor,":");
        check(!access(jar,R_OK));
    }
    free(paths);
    logmsg("apexd %s and boot class path present\n",state);
    start_hal("/linkerconfig/suspend-service",1000);
#if TEST_RAM_VOLD
    start_hal("/linkerconfig/ram-vold",1000);
#endif
#if TEST_SOFTWARE_KEYMINT
    key_service("/linkerconfig/ram-keymint","/data/misc/keystore",1017);
    usleep(500000);
    key_service("/system/bin/keystore2","/data/misc/keystore",1017);
    key_service("/system/bin/gatekeeperd","/data/misc/gatekeeper",1000);
#endif
    start_hal("/system/bin/installd",0);
#if TEST_IMU_READER
    if (imu_ready) start_hal(IMU_READER,1000);
#endif
    idmap_listener();
#if TEST_COMPOSER
    start_hal("/vendor/bin/vndservicemanager",1000);
    start_hal("/vendor/bin/hw/android.hardware.graphics.composer@2.1-service",1000);
#endif
    start_hal("/system/bin/surfaceflinger",1000);
#if TEST_STEREO
    check_stereo();
#endif
#if TEST_HEALTH
    start_hal("/vendor/bin/hw/android.hardware.health@2.0-service.marlin",1000);
    private_dir("/data/misc/apexdata/com.android.art",0771,1082,1082);
#if TEST_SERVICES
    start_statistics();
    start_art_daemon();
    start_memory_services();
    private_dir("/data/misc/net",0770,0,3005);
    isolated_netd();
#if TEST_SOFTWARE_AUDIO
    media_start();
#endif
#else
    start_hal("/apex/com.android.art/bin/artd",1082);
#endif
#endif
    pid_t p=fork();
    check(p>=0);
    if (!p) {
#if TEST_ACTIVITIES
        // The Android init nice limit is inherited by HandlerThread.
        const struct rlimit nice_range={40,40};
        check(!setrlimit(RLIMIT_NICE,&nice_range));
#endif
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
