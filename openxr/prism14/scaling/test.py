# SPDX-License-Identifier: GPL-3.0-only
"""Test uniform source dimensions, default pinning and submit interval reporting."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
from client import configure

scene = Path(os.environ['REPO']) / 'openxr/scene'
original = (scene / 'prism.cpp').read_text()
default = configure(original, None)
assert 'source=%dx%d center=' in default and 'rate.end' not in default
assert 'q.inner!=1280' in default and 'q.innerHeight!=1440' in default
assert '__system_property_get' not in default

for eye in range(384, 1281, 128):
    for source in range(320, eye + 1, 16):
        generated = configure(original, str(source), str(eye))
        assert f'*w="{eye}",*h="{eye*9//8}",*ffr="{source}",*c="0"' in generated
        assert 'f.opts[0]=f.opts[1]=f.opts[2]=1.f;' in generated
        assert 'rate.end(end.layerCount!=0)' in generated
        assert 'swap.sampleCount=swap.faceCount=swap.arraySize=swap.mipCount=1' in generated
        assert 'swap.width=width; swap.height=height;' in generated
        assert f'q.inner!={source} || q.height!={eye*9//8} || q.innerHeight!={source*9//8}' in generated
        if eye == 1280:
            assert configure(original, str(source)) == generated

for source, eye in [('319', None), ('-1', None), ('641', None), ('1296', None),
                    ('1_28', None), ('0', None), ('640', '512'), ('640', '832'),
                    (None, '768'), ('768', '1408')]:
    try:
        configure(original, source, eye)
    except ValueError:
        pass
    else:
        raise AssertionError((source, eye))

with tempfile.TemporaryDirectory() as out:
    binary = Path(out) / 'test'
    subprocess.run([*shlex.split(os.getenv('CXX', 'c++')), '-std=c++17', '-O2',
                    '-Wall', '-Wextra', '-Werror', '-I', scene,
                    Path(__file__).with_suffix('.cpp'), '-o', binary], check=True)
    subprocess.run([binary], check=True)
print('PASS source scaling, eye allocation, bad inputs, warm-up, percentiles and reset')

from summary import summarize
header = 'eye=1280x1440 source=576x648 mode=uniform samples=1 filter=linear\n'
first = 'XR_CLIENT n=24 frame=36 ns=999000000 elapsed_ns=480000000 fps=50.000 median_us=20000 p95_us=20000 max_us=20000\n'
second = 'XR_CLIENT n=24 frame=60 ns=1719000000 elapsed_ns=720000000 fps=33.333 median_us=30000 p95_us=31000 max_us=32000\n'
draw = 'XR_DRAW n=24 frame=36 gpu_n=24 gpu=19000 scene=-1 lighting=-1 resolve=-1 invalid=0 pending=0\n'
report = summarize(header + draw + first + second)
assert report['submissions_per_second'] == 40 and report['worst_window_per_second'] == 33.3333
assert report['worst_window_p95_us'] == 31000 and report['max_us'] == 32000
assert report['gpu_us'] == 19000 and 'scene_us' not in report
for bad in [header, header + second, header + first*2, header*2 + first,
            header + first + second.replace('1719000000', '1719000001')]:
    try:
        summarize(bad)
    except ValueError:
        pass
    else:
        raise AssertionError(bad)
print('PASS elapsed-time weighted rates, missing query fields and discontinuities')
