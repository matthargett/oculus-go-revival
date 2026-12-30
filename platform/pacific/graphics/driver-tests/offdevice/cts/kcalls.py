# SPDX-License-Identifier: Apache-2.0
# Kernel calls per frame, from the stand-in kernel's log (KLOG or FAKE_KGSL_LOG).
#   kcalls.py LOG SUBMISSIONS_PER_FRAME [SKIP_FRAMES]
# Counts over the frames after SKIP_FRAMES (default 10), so start-up is left out.
import re, sys
log, per = sys.argv[1], int(sys.argv[2])
skip = int(sys.argv[3]) if len(sys.argv) > 3 else 10
lines = open(log, errors='replace').read().split('\n')
subs = [i for i, l in enumerate(lines) if 'IOCTL_KGSL_GPU_COMMAND' in l]
frames = len(subs) // per - skip - 1
if frames < 1: sys.exit('not enough frames in the log')
part = lines[subs[skip * per]:subs[(skip + frames) * per]]
count = lambda pat: sum(1 for l in part if re.search(pat, l)) / frames
entries = sum(int(m.group(1)) for l in part for m in [re.search(r'numcmds=(\d+)', l)] if m and 'GPU_COMMAND' in l) / frames
print('frames %d: per frame, kernel submissions %.2f (entries %.2f), allocations %.2f, maps %.2f, frees %.2f, other ioctls %.2f'
      % (frames, count('IOCTL_KGSL_GPU_COMMAND'), entries, count('GPUOBJ_ALLOC|GPUMEM_ALLOC'), count(r'\] mmap'),
         count('GPUOBJ_FREE|GPUMEM_FREE|SHAREDMEM_FREE'), count(r'\] ioctl(?!.*(GPU_COMMAND|_ALLOC|_FREE))')))
