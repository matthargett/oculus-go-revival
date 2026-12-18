// SPDX-License-Identifier: GPL-2.0-only
// Probe Android media services with the guest identities and no PCM devices.
static void media_process(const char *path, int uid,int gid,const gid_t *groups,int count) {
    pid_t pid=fork();
    check(pid>=0);
    if (!pid) {
        android_env();
        check(!setgroups(count,groups) && !setgid(gid) && !setuid(uid));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        for(int i=3;i<1024;i++) close(i);
        execl(path,path,(char*)NULL);
        _exit(127);
    }
    logmsg("%s pid=%d\n",path,pid);
}
static void media_start(void) {
    private_dir("/data/misc/audioserver",0700,1041,1041);
    private_dir("/data/misc/audio",0770,1013,1005);
    private_dir("/data/misc/media",0770,1013,1013);
    private_dir("/data/misc/media/metrics",0770,1013,1013);
    private_dir("/data/misc/media/mediadrm",0770,1013,1013);
    const gid_t extract[]={1026,1031};
    const gid_t audio[]={1006,1026,1013,1031,3002,3001,3007,3010};
    media_process("/system/bin/mediametrics",1013,1013,NULL,0);
    media_process("/system/bin/mediaextractor",1040,1026,extract,2);
    start_sound_hal();
    media_process("/system/bin/audioserver",1041,1005,audio,8);
}
