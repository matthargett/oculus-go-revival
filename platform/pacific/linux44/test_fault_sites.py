# SPDX-License-Identifier: GPL-2.0-only
"""Offline checks for the optional arm64 fault-site profile."""
from pathlib import Path
import os
import subprocess
from tempfile import TemporaryDirectory
from unittest import TestCase, main

from pmu_report import records, report
from test_pmu import TEXT


def capture(fields):
    sample = f"""PMU streams requested=4 failed=0 errno=0
PMU rings records=1 lost=0 skipped=0 bad=0 throttle=0
PMU fault ns=500 pid=12 tid=12 cpu=0 major=0{fields}
PMU end"""
    return report(next(records(TEXT.replace('PMU end',sample))))


class FaultSites(TestCase):
    def test_parser(self):
        self.assertNotIn('lr',capture('')['faults'][0])
        fields=' pc=libc.so+53008 lr=vulkan.msm8996.so+11dddc area=kgsl-3d0'
        f=capture(fields)['faults'][0]
        self.assertEqual(f['pc'],'libc.so+53008')
        self.assertEqual(f['area'],'kgsl-3d0')
        self.assertEqual(f['lr'],'vulkan.msm8996.so+11dddc')
        self.assertEqual(capture(' pc=unknown lr=unknown area=unknown')['faults'][0]['lr'],
                         'unknown')
        for edit in (' pc=unknown',fields+' area=file',fields+' ip=0',
                     fields.replace('libc.so','/libc.so'),fields.replace('53008','100000000'),
                     fields.replace('53008','-1'),fields.replace('kgsl-3d0','kgsl-3d0+12000'),
                     fields.replace('vulkan.msm8996.so','unlisted.so')):
            with self.subTest(edit=edit),self.assertRaises(ValueError):
                capture(edit)

    def test_sampler(self):
        base=Path(__file__).resolve().parent
        source=(base/'pacific-counters.c').read_text()
        def block(start,end):
            pos=source.index(start)
            return source[pos:source.index(end,pos)]
        code=r"""
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define PACIFIC_FAULT_SITES 1
#define MAX_TASKS 1
#define N(a) (sizeof(a)/sizeof((a)[0]))
struct perf_event_header { uint32_t type; uint16_t misc,size; };
struct perf_event_mmap_page { uint64_t data_head,data_tail; };
enum { PERF_RECORD_SAMPLE, PERF_RECORD_LOST, PERF_RECORD_THROTTLE, PERF_RECORD_UNTHROTTLE };
enum { PERF_RECORD_MISC_CPUMODE_MASK=7, PERF_RECORD_MISC_USER=2 };
enum { PERF_SAMPLE_REGS_ABI_NONE, PERF_SAMPLE_REGS_ABI_32, PERF_SAMPLE_REGS_ABI_64 };
"""
        code+=block('#define RING_PAGE','static void open_fault_streams')
        code+=block('static void ring_copy','static void collect_faults')
        code+=r"""
static void sample(uint16_t size,uint64_t abi,uint16_t misc){
    _Alignas(8) uint8_t mem[RING_PAGE*2]={0};
    struct perf_event_mmap_page *page=(void*)mem;
    uint8_t *data=mem+RING_PAGE;
    // Manually encoded ABI words, independent of struct layout.
    uint64_t words[]={PERF_RECORD_SAMPLE|((uint64_t)misc<<32)|((uint64_t)size<<48),
                      0x1050, (34ULL<<32)|12, 500, 0x5123, 2, abi, 0x2060};
    assert(size<=sizeof words);
    page->data_tail=RING_PAGE-16;
    page->data_head=page->data_tail+size;
    memcpy(data+RING_PAGE-16,words,16);
    memcpy(data,words+2,size-16);
    drain(page,34,0,RING_PAGE,1);
    assert(page->data_tail==page->data_head);
}
int main(void){
    (void)stream;(void)fail;(void)site_snapshot;
    FILE *in=tmpfile();
    assert(in);
    fputs("1000-2000 r-xp 00002000 00:00 1 /system/lib64/libc.so\n"
          "2000-3000 r-xp 00001000 00:00 2 /vulkan.msm8996.so\n"
          "3000-4000 r-xp 00000000 00:00 3 /private/secret.so\n"
          "4000-5000 rw-p 00000000 00:00 1 /libc.so\n"
          "5000-6000 rw-s ffff00000000 00:00 2 /dev/kgsl-3d0\n"
          "6000-7000 r-xp ffffffff 00:00 2 /libc.so\n"
          "7000-8000 rw-p 0 00:00 0 [anon:private]\n"
          "8000-9000 rw-p 0 00:00 0 anon_inode:dmabuf\n",in);
    rewind(in);
    site_maps(in);
    fclose(in);
    assert(nregions==8 && !mapping(0x9000));
    assert(!locate_code(0x3000).module && !locate_code(0x4000).module);
    assert(!locate_code(0x6001).module && mapping(0x7000)->area==AREA_ANON);
    assert(mapping(0x8000)->area==AREA_DMABUF);
    app_pid=12;
    sample(64,2,2); sample(56,0,2); sample(64,1,2); sample(64,2,1);
    assert(nfault==4 && !bad && faults[0].ns==500 && faults[0].cpu==2);
    assert(!sites[1].lr.module && !sites[2].lr.module);
    assert(!sites[3].pc.module && !sites[3].lr.module && !sites[3].area);
    sample(64,0,2); sample(56,2,2); sample(64,10,2); sample(48,0,2);
    assert(nfault==4 && bad==4);
    report_site(0);
    return 0;
}
"""
        with TemporaryDirectory() as d:
            exe=Path(d)/'test'
            subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra',
                            '-Werror','-I',str(base),'-x','c','-','-o',exe],
                           input=code.encode(),cwd=d,check=True)
            actual=subprocess.check_output([exe],cwd=d,timeout=5,text=True)
        self.assertEqual(actual,' pc=libc.so+2050 lr=vulkan.msm8996.so+1060 area=kgsl-3d0')


if __name__=='__main__':
    main()
