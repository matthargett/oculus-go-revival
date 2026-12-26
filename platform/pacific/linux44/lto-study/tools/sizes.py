#!/usr/bin/env python3
"""Size report for kernel build directories. usage: sizes.py OUT [OUT...]"""
import subprocess, sys, os, glob
K = os.environ['K']
def nm(vmlinux):
    d = {}
    for l in subprocess.run([K + '/llvm/bin/llvm-nm', vmlinux], capture_output=True, text=True, check=True).stdout.splitlines():
        a = l.split()
        if len(a) == 3: d[a[2]] = int(a[0], 16)
    return d
def secs(vmlinux):
    d = {}
    for l in subprocess.run([K + '/llvm/bin/llvm-size', '-A', vmlinux], capture_output=True, text=True, check=True).stdout.splitlines():
        a = l.split()
        if len(a) == 3 and a[1].isdigit(): d[a[0].strip('"')] = (int(a[1]), int(a[2]))
    return d
def report(out):
    v = os.path.join(K, out, 'vmlinux')
    s = nm(v); sc = secs(v)
    def span(a, b): return s[b] - s[a]
    # contents (sum of section sizes inside each region of the image)
    def insum(lo, hi): return sum(sz for n, (sz, ad) in sc.items() if ad and lo <= ad < hi)
    r = {}
    r['.text'] = sc['.text'][0]
    r['text_all'] = insum(s['_text'], s['_etext'])            # .head.text + .text
    r['.rodata'] = sc['.rodata'][0]
    r['rodata_all'] = insum(s['__start_rodata'], s['__init_begin'])  # .rodata, ksymtab, kcrctab, __param, ex_table, bug_table...
    r['init_all'] = insum(s['__init_begin'], s['__init_end'])
    r['.init.text'] = sc['.init.text'][0]; r['.init.data'] = sc['.init.data'][0]
    r['.data'] = sc['.data'][0]
    r['data_all'] = insum(s['_sdata'], s['_edata'])
    r['.bss'] = sc['.bss'][0]
    r['resident_content'] = r['text_all'] + r['rodata_all'] + r['data_all'] + r['.bss']
    # what the kernel actually keeps reserved after free_initmem(): [_text,_end) minus [__init_begin,__init_end)
    r['resident_span'] = (s['_end'] - s['_text']) - (s['__init_end'] - s['__init_begin'])
    r['image_span'] = s['_end'] - s['_text']
    b = os.path.join(K, out, 'arch/arm64/boot')
    for f in ('Image', 'Image.gz', 'Image.gz-dtb'):
        p = os.path.join(b, f); r[f] = os.path.getsize(p) if os.path.exists(p) else -1
    kos = glob.glob(os.path.join(K, out, '**/*.ko'), recursive=True)
    r['modules_files'] = sum(os.path.getsize(k) for k in kos); r['n_modules'] = len(kos)
    mt = 0
    for k in kos:
        o = subprocess.run([K + '/llvm/bin/llvm-size', k], capture_output=True, text=True).stdout.splitlines()[-1].split()
        mt += int(o[3])
    r['modules_loaded(text+data+bss)'] = mt
    r['orphans'] = sum(1 for n in sc if 'compoundliteral' in n or n.startswith('.data..L') or n.startswith('.text.') or n.startswith('.bss.'))
    return r
outs = sys.argv[1:]
res = {o: report(o) for o in outs}
keys = list(res[outs[0]].keys())
print('%-30s' % 'metric' + ''.join('%16s' % o for o in outs))
for k in keys:
    print('%-30s' % k + ''.join('%16d' % res[o][k] for o in outs))
b = res[outs[0]]
print('\nresident delta vs %s (KiB):' % outs[0])
for o in outs[1:]:
    print('  %-16s content %+9.1f   reserved-span %+9.1f   .text %+9.1f (%+.2f%%)' % (o, (res[o]['resident_content'] - b['resident_content']) / 1024,
          (res[o]['resident_span'] - b['resident_span']) / 1024, (res[o]['.text'] - b['.text']) / 1024, 100.0 * (res[o]['.text'] - b['.text']) / b['.text']))
