// SPDX-License-Identifier: GPL-2.0-only
// Short-lived direct hardware probes. Never mount persistent filesystems.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <linux/reboot.h>

static int logfd;
void report(const char *fmt, ...) __attribute__((format(printf,1,2)));
void report(const char *fmt, ...)
{
    char raw[470], line[512];
    va_list a;
    va_start(a,fmt);
    vsnprintf(raw,sizeof(raw),fmt,a);
    va_end(a);
    int n=snprintf(line,sizeof(line),"<4>pacific-lab: %s\n",raw);
    if(n>0 && n<(int)sizeof(line)) write(logfd,line,n);
}

#ifdef LAB_ADSP
#include "probe-adsp.h"
#endif

#ifdef LAB_ANDROID
#include "probe-android.h"
#endif

#ifdef LAB_DISPLAY
#include "probe-display.h"
#endif

#ifdef LAB_KGSL
#include "probe-kgsl.h"
#endif

#ifdef LAB_NATIVE
#include "probe-native.h"
#endif

#ifdef LAB_VENUS
#include "probe-venus.h"
#ifdef LAB_VENUS_FRAME
#include "probe-venus-frame.h"
#endif
#endif
#ifdef LAB_IMU
#include "probe-imu.h"
#endif

#ifdef LAB_BT
#include "probe-bt.h"
#ifdef PACIFIC_HID
static void probe_peer(void)
{
    uint8_t peer[7];
    if (bt_file("/bt-peer",peer,sizeof peer)!=6 || !bt_have_local() || !memcmp(peer,bt_local,6)) {
        report("invalid pinned peer");
        return;
    }
    probe_bt_pair(peer);
}
#endif
#endif

static void bounded(void (*fn)(void), int seconds)
{
    pid_t task=fork();
    if(task==0){ fn(); _exit(0); }
    if(task<0){ report("fork failed %d",errno); return; }
    int status;
    for(int tick=0;tick<seconds*20;tick++){
        if(waitpid(task,&status,WNOHANG)==task) {
            report("worker exit %#x",status);
            return;
        }
        usleep(50000);
    }
    report("worker deadline after %ds",seconds);
    kill(task,SIGKILL);
    usleep(100000);
}

int main(void)
{
    if(getppid()!=1) return 2;
    logfd=open("/dev/kmsg",O_WRONLY|O_CLOEXEC);
    struct utsname u;
    if(uname(&u) || strcmp(u.release,"4.4.302-pacific") || strcmp(u.machine,"aarch64")) return 3;
    report("started %s",u.release);
#ifdef LAB_ADSP
    bounded(probe_adsp,25);
#endif
#ifdef LAB_ANDROID
    bounded(probe_android,8);
#endif
#ifdef LAB_DISPLAY
    bounded(probe_display,LAB_HOLD*2+15);
#endif
#ifdef LAB_KGSL
    bounded(probe_kgsl,10);
#endif
#ifdef LAB_NATIVE
    bounded(probe_native,55);
#endif
#ifdef LAB_VENUS
    bounded(probe_venus,20);
#ifdef LAB_VENUS_FRAME
    bounded(probe_venus_frame,25);
#endif
#endif
#ifdef LAB_IMU
    bounded(probe_imu,6);
#endif
#ifdef PACIFIC_HID
    bounded(probe_peer,105);
#elif defined(LAB_BT)
    bounded(probe_bt,25);
#endif
    return 0;
}
