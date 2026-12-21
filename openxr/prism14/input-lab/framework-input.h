// SPDX-License-Identifier: GPL-2.0-only
// Optional Android 14 RAM lab only. A single synthetic gamepad. No host
// input node and no uinput FD is shared with any Android process.
#if !ALLOCATOR || !TEST_ACTIVITIES
#error "The private activity lab device tree is required"
#endif
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/sysmacros.h>
#include <time.h>
#define INPUT_GAMEPAD "Prism RAM Lab Pad"
static long long pad_clock(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
static int pad_dev(const char *sys,unsigned maj,dev_t *number){
    FILE *s=fopen(sys,"re");
    if(!s)return -1;
    unsigned a,b;
    int n=fscanf(s,"%u:%u",&a,&b);
    fclose(s);
    if(n!=2||a!=maj||b>4095)return -1;
    *number=makedev(a,b);
    return 0;
}
static int pad_send(int fd,unsigned key,int state){
    struct input_event events[2]={
        {.type=EV_KEY,.code=key,.value=state},
        {.type=EV_SYN,.code=SYN_REPORT}};
    return write(fd,events,sizeof(events))==sizeof(events);
}
#if INPUT_LAB_HOME
static void pad_run(int fd){
    // Shell can trigger one finite, fixed pattern once. No command parsing.
    struct stat s;
    for(int i=0;i<1800;i++){
        if(!lstat("/data/local/tmp/prism-pad-start",&s)&&S_ISREG(s.st_mode)&&s.st_uid==2000&&!s.st_size)break;
        if(i==1799)_exit(0);
        usleep(100000);
    }
    for(int i=0;i<24;i++){
        const unsigned key=i%2?KEY_LEFT:KEY_RIGHT;
        long long t0=pad_clock();
        int ok=pad_send(fd,key,1);
        long long t1=pad_clock();
        logmsg("PRISM_UINPUT %d %u %lld %lld %d\n",i+1,key,t0,t1,ok);
        if(!ok)_exit(3);
        usleep(36000);
        if(!pad_send(fd,key,0))_exit(4);
        usleep(222000+(i*19u%41u)*1000u);
    }
    // Hold device unchanged so hot-unplug does not restart the foreground APK.
    logmsg("PRISM_UINPUT finish\n");
    sleep(270);
    _exit(0);
}
#else
static void pad_run(int fd){
    // Shell can trigger one finite, fixed pattern once. No command parsing.
    static const char *names[]={"/data/local/tmp/prism-run-ref",
                                "/data/local/tmp/prism-run-boost"};
    // Two test windows. No gamepad activity before the launcher enters the
    // target application. Variations in inter-key spacing walk display phase.
    for(unsigned run=0;run<2;run++){
        struct stat s;
        for(int i=0;i<1800;i++){
            if(!lstat(names[run],&s)&&S_ISREG(s.st_mode)&&s.st_uid==2000&&!s.st_size)break;
            if(i==1799)_exit(0);
            usleep(100000);
        }
        for(int i=0;i<96;i++){
            const unsigned key=i%2?KEY_LEFT:KEY_RIGHT;
            long long t0=pad_clock();
            int ok=pad_send(fd,key,1);
            long long t1=pad_clock();
            logmsg("PRISM_UINPUT %u %d %u %lld %lld %d\n",run,i+1,key,t0,t1,ok);
            if(!ok)_exit(3);
            usleep(36000);
            if(!pad_send(fd,key,0))_exit(4);
            usleep(370000+(i*79u%169u)*1000u);
        }
    }
    // Hold device unchanged so hot-unplug does not restart the foreground APK.
    logmsg("PRISM_UINPUT finish\n");
    sleep(270);
    _exit(0);
}
#endif
static int lab_gamepad_create(int fd){
    struct uinput_user_dev pad={.name=INPUT_GAMEPAD,
        .id={.bustype=BUS_VIRTUAL,.vendor=0xffff,.product=0x2701,.version=1}};
    unsigned keys[]={KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_ENTER,BTN_SOUTH,BTN_EAST};
    if(ioctl(fd,UI_SET_EVBIT,EV_KEY))return -1;
    for(unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++)
        if(ioctl(fd,UI_SET_KEYBIT,keys[i]))return -2;
    if(write(fd,&pad,sizeof(pad))!=sizeof(pad)||ioctl(fd,UI_DEV_CREATE))return -3;
    char name[80]={0},sys[160],event[64];
    if(ioctl(fd,UI_GET_SYSNAME(sizeof(name)),name)<0||strncmp(name,"input",5)||
       !name[5]||strspn(name+5,"0123456789")!=strlen(name+5))return -4;
    dev_t dev=0;
    int id;
    for(id=0;id<64;id++){
        snprintf(sys,sizeof(sys),"/sys/class/input/%s/event%d/dev",name,id);
        if(!pad_dev(sys,13,&dev))break;
    }
    if(!dev)return -5;
    if(mkdir("/dev/input",0755)&&errno!=EEXIST)return -6;
    snprintf(event,sizeof(event),"/dev/input/event%d",id);
    if(mknod(event,S_IFCHR|0600,dev))return -7;
    int e=open(event,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    char n[80]={0};
    int valid=e>=0&&ioctl(e,EVIOCGNAME(sizeof(n)),n)>0&&!strcmp(n,INPUT_GAMEPAD);
    if(e>=0)close(e);
    if(!valid||chmod("/dev/input",0755)||chown(event,1000,1004)||chmod(event,0660)){
        unlink(event);
        return -8;
    }
    return id;
}
// Called after chroot. Make the injector inaccessible before Android starts.
static void lab_input_start(void){
    dev_t number;
    if(pad_dev("/sys/class/misc/uinput/dev",10,&number) ||
       mknod("/dev/pad-init",S_IFCHR|0600,number)){
        logmsg("PRISM_UINPUT unavailable errno=%d\n",errno);return;
    }
    int fd=open("/dev/pad-init",O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    check(!unlink("/dev/pad-init"));
    if(fd<0){logmsg("PRISM_UINPUT open errno=%d\n",errno);return;}
    int event=lab_gamepad_create(fd);
    if(event<0){logmsg("PRISM_UINPUT setup step=%d errno=%d\n",event,errno);close(fd);return;}
    pid_t child=fork();
    if(!child){
        if(setgroups(0,NULL)||setgid(2000)||setuid(2000)||
           prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL))_exit(2);
        for(int j=3;j<1024;j++)if(j!=fd)close(j);
        logfd=open("/data/local/tmp/prism-pad-log",O_WRONLY|O_CLOEXEC|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
        if(logfd<0||prctl(PR_SET_DUMPABLE,0,0,0,0))_exit(7);
        pad_run(fd);
        _exit(0);
    }
    close(fd);
    logmsg("PRISM_UINPUT event=%d pid=%d\n",event,(int)child);
}
