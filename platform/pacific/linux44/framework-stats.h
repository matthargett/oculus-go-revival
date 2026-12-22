// SPDX-License-Identifier: GPL-2.0-only
static void start_statistics(void) {
    private_dir("/data/misc/apexdata/com.android.tethering",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.tethering/netstats",0700,1000,1000);
    private_dir("/data/misc/apexdata/com.android.permission",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.adservices",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.wifi",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.bluetooth",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.configinfrastructure",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.scheduling",0770,1000,1000);
    private_dir("/data/misc/apexdata/com.android.os.statsd",0770,1066,1000);
    private_dir("/data/misc/stats-active-metric",0770,1066,1000);
    private_dir("/data/misc/stats-data",0770,1066,1000);
    private_dir("/data/misc/stats-data/restricted-data",0770,1066,1000);
    private_dir("/data/misc/stats-metadata",0770,1066,1000);
    private_dir("/data/misc/stats-service",0770,1066,1000);
    private_dir("/data/misc/train-info",0770,1066,1000);
    pid_t child=fork();
    check(child>=0);
    if (!child) {
        android_env();
        int sock=inherited_socket("statsdw",SOCK_DGRAM,0222),on=1;
        check(!setsockopt(sock,SOL_SOCKET,SO_PASSCRED,&on,sizeof(on)));
        check(!chown("/dev/socket/statsdw",1066,1066));
        gid_t log=1007;
        check(!setgroups(1,&log) && !setgid(1066) && !setuid(1066));
        check(!prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0));
        for(int i=3;i<1024;i++)if(i!=sock)close(i);
        execl("/apex/com.android.os.statsd/bin/statsd","statsd",(char*)NULL);
        _exit(127);
    }
    logmsg("statsd pid=%d\n",child);
}
