// SPDX-License-Identifier: GPL-2.0-only
// Probe Android media services with the guest identities and no PCM devices.
static void media_process(const char *path, int uid,int gid,const gid_t *groups,int count) {
    pid_t pid=fork();
    check(pid>=0);
    if (!pid) {
        android_env();
        check(!setgroups(count,groups) && !setgid(gid) && !setuid(uid));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
#if TEST_SOFTWARE_MEDIA
        int nullfd=open("/dev/null",O_RDWR);
        if (nullfd<0 || dup2(nullfd,0)<0) _exit(7);
#endif
        for(int i=3;i<1024;i++) close(i);
        execl(path,path,(char*)NULL);
        _exit(127);
    }
    logmsg("%s pid=%d\n",path,pid);
}
#if TEST_SOFTWARE_MEDIA
// The donor ships only a 32-bit mediaserver. Invoke its APEX interpreter
// directly since the ARM64 root intentionally lacks /system/bin/linker.
static void media_player32(void) {
    const char *path="/odm/system/bin/mediaserver";
    const char *linker="/apex/com.android.runtime/bin/linker";
    check(!access(path,X_OK) && !access(linker,X_OK));
    pid_t pid=fork();
    check(pid>=0);
    if (!pid) {
        const gid_t graphics[]={1003};
        android_env();
        check(!setgroups(1,graphics) && !setgid(1013) && !setuid(1013));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        setenv("LD_LIBRARY_PATH","/odm/system/lib:/apex/com.android.runtime/lib/bionic:"
               "/apex/com.android.os.statsd/lib:/apex/com.android.i18n/lib:/apex/com.android.media/lib",1);
        int nullfd=open("/dev/null",O_RDWR);
        if (nullfd<0) _exit(7);
        for (int i=0;i<3;i++) if (dup2(nullfd,i)<0) _exit(7);
        for (int i=3;i<1024;i++) close(i);
        execl(linker,linker,path,(char*)NULL);
        _exit(127);
    }
    logmsg("%s pid=%d\n",path,pid);
}
#endif
static void media_start(void) {
    private_dir("/data/misc/audioserver",0700,1041,1041);
    private_dir("/data/misc/audio",0770,1013,1005);
    private_dir("/data/misc/media",0770,1013,1013);
    private_dir("/data/misc/media/metrics",0770,1013,1013);
    private_dir("/data/misc/media/mediadrm",0770,1013,1013);
#if TEST_SOFTWARE_MEDIA
    const gid_t extract[]={1026,1031,1003};
#else
    const gid_t extract[]={1026,1031};
#endif
    const gid_t audio[]={1006,1026,1013,1031,3002,3001,3007,3010};
    media_process("/system/bin/mediametrics",1013,1013,NULL,0);
    media_process("/system/bin/mediaextractor",1040,1026,extract,sizeof(extract)/sizeof(*extract));
    start_sound_hal();
    media_process("/system/bin/audioserver",1041,1005,audio,8);
#if TEST_SOFTWARE_MEDIA
    const gid_t graphics[]={1003};
    media_process("/apex/com.android.media.swcodec/bin/mediaswcodec",1046,1046,graphics,1);
    media_player32();
#endif
}
