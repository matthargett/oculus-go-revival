#!/usr/bin/env python3
"""Profile coverage by kernel subsystem.
usage: K=workdir cover.py NAME=file.proftext [NAME=file.proftext ...]
       (text profiles from `llvm-profdata merge --text`; env OBJ names the
       non-LTO build directory used to attribute global functions, default
       out-virt-fax-base)

A function counts as entered when any of its counters is non-zero. Static
functions are attributed by the source path in their profile name, global
functions by the object file that defines them. Static inline helpers from
headers carry the path of the .c file that includes them, so they are counted
in that file's group."""
import os, subprocess, sys

K = os.environ['K']
OBJ = os.path.join(K, os.environ.get('OBJ', 'out-virt-fax-base'))
SRC = os.path.join(K, 'kernel') + '/'
GROUPS = [
    ('scheduler', ['kernel/sched/']),
    ('futex', ['kernel/futex.o', 'kernel/futex_compat.o']),
    ('epoll', ['fs/eventpoll.o']),
    ('unix sockets', ['net/unix/']),
    ('shmem/memfd', ['mm/shmem.o']),
    ('binder', ['drivers/android/']),
    ('ashmem', ['drivers/staging/android/ashmem.o']),
    ('sync', ['drivers/staging/android/sync.o', 'drivers/staging/android/sw_sync.o',
              'drivers/staging/android/sync_debug.o', 'drivers/staging/android/oneshot_sync.o']),
    ('ion', ['drivers/staging/android/ion/']),
    ('kgsl/adreno', ['drivers/gpu/msm/']),
    ('mdss', ['drivers/video/fbdev/msm/']),
]

def objects(spec):
    if spec.endswith('.o'):
        p = os.path.join(OBJ, spec)
        return [p] if os.path.exists(p) else []
    out = []
    for d, _, fs in os.walk(os.path.join(OBJ, spec)):
        out += [os.path.join(d, f) for f in fs if f.endswith('.o') and f != 'built-in.o' and not f.startswith('.')]
    return out

def globals_of(objs):
    names = set()
    for i in range(0, len(objs), 200):
        r = subprocess.run([K + '/llvm/bin/llvm-nm', '--defined-only'] + objs[i:i + 200], capture_output=True, text=True)
        for l in r.stdout.splitlines():
            a = l.split()
            if len(a) == 3 and a[1] in 'TW':
                names.add(a[2])
    return names

def read(path):
    """name -> True if any counter is non-zero (records are separated by blank lines)"""
    d = {}
    for rec in open(path).read().split('\n\n'):
        ls = [l for l in rec.split('\n') if l]
        if '# Func Hash:' not in ls: continue
        name = ls[ls.index('# Func Hash:') - 1]
        k = ls.index('# Counter Values:'); n = int(ls[ls.index('# Num Counters:') + 1])
        d[name] = d.get(name, False) or any(int(x) for x in ls[k + 1:k + 1 + n])
    return d

profs = [(a.split('=')[0], read(a.split('=')[1])) for a in sys.argv[1:]]
allnames = set()
for _, d in profs: allnames |= set(d)

def members(specs):
    objs = [o for s in specs for o in objects(s)]
    g = globals_of(objs) if objs else set()
    m = set()
    for n in allnames:
        if ';' in n:
            path = n.split(';')[0]
            rel = path[len(SRC):] if path.startswith(SRC) else path
            for s in specs:
                if (s.endswith('/') and rel.startswith(s)) or (s.endswith('.o') and rel == s[:-2] + '.c'):
                    m.add(n); break
        elif n in g:
            m.add(n)
    return m, len(objs)

print('%-14s %8s %8s' % ('group', 'objects', 'records') + ''.join(' %14s' % n for n, _ in profs))
for gname, specs in GROUPS:
    m, nobj = members(specs)
    print('%-14s %8d %8d' % (gname, nobj, len(m)) + ''.join(' %14d' % sum(1 for x in m if d.get(x)) for _, d in profs))
print('%-14s %8s %8d' % ('all functions', '', len(allnames)) + ''.join(' %14d' % sum(1 for x in d.values() if x) for _, d in profs))
