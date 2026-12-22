# SPDX-License-Identifier: GPL-2.0-only
"""Test the temporary GPU clock experiment entirely in a private directory."""
import pathlib
import subprocess
import tempfile
import unittest


class TestGpuTrial(unittest.TestCase):
    def test_limits(self):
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
    const char *freqs="652800000 510000000 315000000 214000000 ";
    assert(gpu_level(freqs,3)==1);
    assert(gpu_level(freqs,1)==-1);
    assert(gpu_level(freqs,0)==-1);
    assert(gpu_level(freqs,4)==-1);
    assert(gpu_level("510000000 300000000",1)==-1);
    assert(gpu_level("652800000 510000000 315000000 junk",2)==-1);
    assert(gpu_level("315000000 510000000 214000000",2)==-1);
    assert(gpu_level("652800000 315000000 214000000",2)==-1);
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
                            '-I', str(pathlib.Path(__file__).resolve().parent), '-x', 'c',
                            '-', '-o', 'fixture'], input=program, text=True, cwd=root, check=True)
            subprocess.run(['./fixture'], cwd=root, check=True)
