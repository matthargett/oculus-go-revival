# SPDX-License-Identifier: GPL-2.0-only
"""Test the temporary GPU clock experiment entirely in a private directory."""
import pathlib
import subprocess
import tempfile
import unittest


class TestGpuTrial(unittest.TestCase):
    def test_limits(self):
        self.run_worker(False)

    def test_direct_ahb(self):
        self.run_worker(True)

    def run_worker(self, direct):
        program = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <time.h>
#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME CLOCK_MONOTONIC
#endif
static int fixture_open(const char *file, int flags) {
    assert(file[0] == '/');
    return open(file+1, flags);
}
static DIR *fixture_dir(const char *file) {
    assert(file[0] == '/');
    return opendir(file+1);
}
#if TEST_KGSL_AHB
#include <setjmp.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <errno.h>
static int trial, now_ms;
static jmp_buf worker;
static int fixture_access(const char *path, int mode) {
    assert(mode==F_OK);
    if (strstr(path,"gpu315-start") && trial!=2 && now_ms>=139000) return 0;
    if (strstr(path,"gpu315-stop") && ((trial==0 && now_ms>=211000) || trial==3)) return 0;
    errno=ENOENT;
    return -1;
}
static int fixture_uname(struct utsname *name) {
    strcpy(name->release,"4.4.302-pacific");
    return 0;
}
static int fixture_clock(clockid_t ignored, struct timespec *t) {
    (void)ignored;
    t->tv_sec=now_ms/1000;
    t->tv_nsec=0;
    return 0;
}
static void advance(int ms) {
    now_ms+=ms;
    assert(now_ms<=223500);
    if (trial==4 && now_ms>=155000) {
        FILE *f=fopen("sys/class/thermal/thermal_zone1/temp","w");
        assert(f);
        fputs("760\n",f);
        fclose(f);
    }
}
#define clock_gettime fixture_clock
#define getuid() 0
#define uname fixture_uname
#define fork() 0
#define sleep(s) advance(1000*(s))
#define usleep(us) advance((us)/1000)
#define access fixture_access
#define _exit(x) longjmp(worker,1)
#endif
#define open fixture_open
#define opendir fixture_dir
#define logmsg(...) fprintf(stderr, __VA_ARGS__)
#include "kgsl-min.h"
#undef open
#undef opendir
static void put(const char *file, const char *s) {
    FILE *f = fopen(file+1, "w");
    assert(f);
    assert(fputs(s, f) >= 0);
    assert(fclose(f) == 0);
}
int main(void) {
    (void)pacific_gpu_trial;
#if TEST_KGSL_AHB
    const char *freqs="652800000 510000000 315000000 214000000 133000000 ";
    assert(gpu_level(freqs,4)==2);
    assert(gpu_level(freqs,2)==-1);
    assert(gpu_level("652800000 510000000 214000000",2)==-1);
    assert(gpu_level("315000000 214000000",1)==-1);
#else
    const char *freqs="652800000 510000000 315000000 214000000 ";
    assert(gpu_level(freqs,3)==1);
    assert(gpu_level(freqs,1)==-1);
    assert(gpu_level(freqs,0)==-1);
    assert(gpu_level(freqs,4)==-1);
    assert(gpu_level("510000000 300000000",1)==-1);
    assert(gpu_level("652800000 510000000 315000000 junk",2)==-1);
    assert(gpu_level("315000000 510000000 214000000",2)==-1);
    assert(gpu_level("652800000 315000000 214000000",2)==-1);
#endif
    assert(!gpu_ready());
    put(GPU_MIN,"3\n");
    put(GPU_DIR "/thermal_pwrlevel","0\n");
    put(GPU_DIR "/max_pwrlevel","0\n");
    put("/sys/devices/system/cpu/online","0-3\n");
    put("/sys/devices/soc/unit-bcl/type","bcl_peripheral\n");
    put("/sys/devices/soc/unit-bcl/mode","enabled\n");
    put("/sys/devices/soc/unit-bcl/hotplug_status","0\n");
    assert(!gpu_ready());
    put("/sys/class/thermal/thermal_zone1/type","tsens_tz_sensor1\n");
    put("/sys/class/thermal/thermal_zone1/temp","750\n");
    assert(gpu_ready());
#if TEST_KGSL_AHB
    put(GPU_DIR "/gpu_available_frequencies",freqs);
    // Normal stop, hard deadline, missing start, stale stop, early TSENS abort.
    const int expected_ms[]={211000,223000,166000,139000,155000};
    for (trial=0;trial<5;trial++) {
        put(GPU_MIN,"4\n");
        put("/sys/class/thermal/thermal_zone1/temp","600\n");
        now_ms=0;
        if (!setjmp(worker)) {
            pacific_gpu_trial();
            assert(!"worker did not run");
        }
        assert(gpu_value(GPU_MIN)==4);
        assert(now_ms==expected_ms[trial]);
    }
#endif
    assert(gpu_set_min(1) && gpu_value(GPU_MIN)==1);
    put("/sys/class/thermal/thermal_zone1/temp","760\n");
    assert(!gpu_ready());
    assert(gpu_set_min(3) && gpu_value(GPU_MIN)==3);
    put("/sys/class/thermal/thermal_zone1/temp","501\n");
    put(GPU_DIR "/thermal_pwrlevel","2\n");
    assert(!gpu_ready());
    put(GPU_DIR "/thermal_pwrlevel","0\n");
    put(GPU_DIR "/max_pwrlevel","1\n");
    assert(!gpu_ready());
    put(GPU_DIR "/max_pwrlevel","0\n");
    put("/sys/devices/system/cpu/online","0-1\n");
    assert(!gpu_ready());
    put("/sys/devices/system/cpu/online","0-3\n");
    put("/sys/devices/soc/unit-bcl/hotplug_status","12\n");
    assert(!gpu_ready());
    put("/sys/devices/soc/unit-bcl/hotplug_status","0\n");
    put("/sys/devices/soc/unit-bcl/mode","disabled\n");
    assert(!gpu_ready());
}
"""
        with tempfile.TemporaryDirectory() as root:
            for path in ('devices/soc/unit-bcl', 'devices/system/cpu', 'class/thermal/thermal_zone1',
                         'class/kgsl/kgsl-3d0'):
                (pathlib.Path(root) / 'sys' / path).mkdir(parents=True)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            f'-DTEST_KGSL_AHB={int(direct)}',
                            '-I', str(pathlib.Path(__file__).resolve().parent), '-x', 'c',
                            '-', '-o', 'fixture'], input=program, text=True, cwd=root, check=True)
            run = subprocess.run(['./fixture'], cwd=root, check=True,
                                 text=True, stderr=subprocess.PIPE)
            if direct:
                self.assertEqual(run.stderr.count('applied=1 previous=4 target=2'), 3)
                self.assertEqual(run.stderr.count('restored=1'), 3)
                self.assertEqual(run.stderr.count('skipped'), 2)
                for message in ('guard=tsens value=760', 'guard=bcl-hotplug mask=12',
                                'guard=bcl-mode mode=disabled', 'guard=online value=0-1',
                                'guard=levels thermal=2 max=0', 'guard=levels thermal=0 max=1',
                                'reason=stop', 'reason=deadline', 'reason=guard'):
                    self.assertIn(message, run.stderr)
