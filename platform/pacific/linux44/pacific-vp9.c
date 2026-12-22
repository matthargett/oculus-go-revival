// SPDX-License-Identifier: GPL-2.0-only
// Standalone decoder test for the recovery shell. Never installed into Android.
#include <stdarg.h>
#include <stdio.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
static void report(const char *fmt,...) {
    va_list ap;
    va_start(ap,fmt);
    vprintf(fmt,ap);
    va_end(ap);
    putchar('\n');
}
#define PACIFIC_VP9_PROBE 1
#include "probe-venus.h"
#include "probe-venus-frame.h"
int main(void) {
    struct utsname u;
    struct timespec before,after;
    setvbuf(stdout,NULL,_IONBF,0);
    if (getuid()!=2000 || geteuid()!=2000 || uname(&u) || strcmp(u.release,"4.4.302-pacific") ||
        access("/dev/block/bootdevice",F_OK)==0 || clock_gettime(CLOCK_MONOTONIC,&before)) return 2;
    probe_venus_frame();
    if (clock_gettime(CLOCK_MONOTONIC,&after)) return 3;
    report("venus VP90 complete elapsed_ms=%.3f",(after.tv_sec-before.tv_sec)*1000.0+
           (after.tv_nsec-before.tv_nsec)/1e6);
    return 0;
}
