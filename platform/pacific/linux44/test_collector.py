#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the collector's pure C parsing and descriptor checks on a host."""
from pathlib import Path
import os
import subprocess
from tempfile import TemporaryDirectory

source = Path(__file__).with_name("pacific-counters.c").read_text()

def block(begin, end):
    a = source.index(begin)
    return source[a:source.index(end, a)]

test = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <ctype.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>
'''
test += block('#define N(a)', 'static const struct {uint32_t type')
test += block('struct statrow', 'struct target')
test += block('static int positive', 'static int stats')
test += block('static int valid', 'static void print_stat')
test += r"""
struct perf_event_header {uint32_t type;uint16_t misc,size;};
enum { PERF_RECORD_SAMPLE, PERF_RECORD_LOST, PERF_RECORD_THROTTLE, PERF_RECORD_UNTHROTTLE };
struct perf_event_mmap_page {uint64_t data_head, data_tail;};
"""
test += block('#define RING_PAGE', 'static void open_fault_streams')
test += block('static void ring_copy', 'static void collect_faults')
test += block('static int lookup', 'int main(').replace('2000', 'getuid()')
test += r'''
int main(void){
    _Alignas(8) uint8_t area[RING_PAGE*2]={0};
    struct perf_event_mmap_page *page=(void*)area;
    struct fault x={.h={.type=PERF_RECORD_SAMPLE,.size=32},.tid=234,.pid=123,.ns=888,.cpu=2};
    uint8_t *data=area+RING_PAGE;
    page->data_tail=RING_PAGE-8;
    memcpy(data+RING_PAGE-8,&x,8);
    memcpy(data,(char*)&x+8,24);
    page->data_head=RING_PAGE+24;
    drain(page,234,1,RING_PAGE);
    assert(nfault==1 && fault_kind[0]==1 && faults[0].cpu==2 && faults[0].ns==888);
    assert(page->data_head==page->data_tail && !bad);
    struct perf_event_header lost_event={.type=PERF_RECORD_LOST,.size=24};
    uint64_t count=932;
    memcpy(data+24,&lost_event,8);
    memcpy(data+40,&count,8);
    page->data_head+=24;
    drain(page,234,1,RING_PAGE);
    assert(lost==932 && !bad);
    memcpy(data+48,&x,32);
    page->data_head+=32;
    drain(page,235,0,RING_PAGE);
    assert(bad==1 && nfault==1);
    page->data_head+=16;
    drain(page,234,0,RING_PAGE);
    assert(bad==2 && nfault==1);
    page->data_head+=RING_PAGE+8;
    drain(page,234,0,RING_PAGE);
    assert(bad==3 && nfault==1 && page->data_head==page->data_tail);
    (void)stream;(void)fail;
    struct statrow a={0}, b={0};
    char stat[]="123 (strange )tag) S 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23";
    char comm[16];
    assert(parse(stat,&a,comm)==0);
    assert(strcmp(comm,"strange__tag")==0);
    assert(a.minflt==10 && a.majflt==12 && a.ut==14 && a.st==15 && a.birth==22);
    b=a;
    assert(valid(&a,&b));
    b.birth++;
    assert(!valid(&a,&b));
    b=a; b.majflt--;
    assert(!valid(&a,&b));
    assert(parse("123 (x) S 4 5",&a,NULL)<0);
    assert(positive("123")==123 && !positive("0") && !positive("23 ") && !positive("-5"));
    assert(lookup("dawn\n",5)==2 && lookup("dawn",4)==2 && lookup("dawn\0x",6)<0);
    assert(lookup("dawnx",5)<0 && lookup("../",3)<0 && lookup("vulkan\n\n",8)<0);
    int d=open(".",O_DIRECTORY|O_RDONLY);
    assert(d>=0 && request(d)<0);
    int f=open("pmu-request",O_EXCL|O_WRONLY|O_CREAT,0600);
    assert(f>=0 && write(f,"vulkan\n",7)==7 && !close(f));
    assert(!link("pmu-request","B") && request(d)<0);
    assert(!unlink("pmu-request") && !symlink("B","pmu-request") && request(d)<0);
    assert(!unlink("pmu-request") && !mkfifo("pmu-request",0600) && request(d)<0);
    assert(!unlink("pmu-request") && !rename("B","pmu-request"));
    assert(request(d)==0 && request(d)<0);
    f=open("pmu-request",O_EXCL|O_WRONLY|O_CREAT,0600);
    assert(f>=0 && write(f,"dawn\0x",6)==6 && !close(f));
    assert(request(d)<0);
    close(d);
    return 0;
}
'''
with TemporaryDirectory() as d:
    exe=Path(d)/'check'
    subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra','-Werror',
                    '-x','c','-','-o',str(exe)],input=test.encode(),cwd=d,check=True)
    subprocess.run([str(exe)],cwd=d,check=True,timeout=3)
print('PASS proc field parsing and PID reuse, token parsing, link, FIFO, malformed file rejection, ring wrap, lost, malformed and misattributed events')
