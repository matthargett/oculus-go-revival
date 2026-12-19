"""Collect Prism timing and optional root diagnostics on a dedicated Pacific."""
import argparse
import re
import shlex
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'pacing'))
import bench
from bench import shell

PACKAGES = {"pixel": "org.gorevival.prism", "gles": "org.gorevival.prism.gles",
            "dawn": "org.gorevival.prism.dawn"}
MATRIX = ["pixel60", "gles60", "dawn60", "dawn72", "gles72", "pixel72", "pixel72-half"]


def measure(name, parent, inner, lighting):
    half = name.endswith('-half')
    api = name.split('-')[0][:-2]
    hz = int(name.split('-')[0][-2:])
    pkg = PACKAGES[api]
    dest = parent / name
    dest.mkdir(parents=True)
    print('Starting', name, 'at', inner, 'pixels per eye axis', flush=True)
    props = {'debug.go.hz': hz, 'debug.go.divisor': 2 if half else 1,
             'debug.go.ffr': 0 if inner == 1024 else inner,
             'debug.go.eye': 1024, 'debug.go.eye_height': 1024, 'debug.go.center': 10}
    previous = {key: shell('getprop', key) for key in props}
    try:
        shell('am force-stop', pkg)
        for key, value in props.items():
            shell('setprop', key, str(value))
        shell('am start -W -n', pkg + '/android.app.NativeActivity')
        time.sleep(5)
        pid = shell('pidof', pkg)
        if not pid.isdecimal():
            raise RuntimeError('Expected one Prism client')
        lines = shell('logcat -d -v threadtime -s Prism:I GoPace:I PacificXR:I GoMarlin:I')
        proof = '\n'.join(r for r in lines.splitlines()
                          if re.search(r'\s' + pid + r'\s+\d+ I ', r) and ' us=' not in r)
        (dest / 'scene.log').write_text(proof + '\n')
        required = [f'render={inner}x{inner}x2 resolve=1024 FFR={int(inner < 1024)}',
                    f'request={hz} result=0 interval={props["debug.go.divisor"]}']
        if lighting:
            required.append('lighting=dual ssgi=6 volume=analytic')
        if api == 'pixel':
            required.append('EGL server wait queued')
        if api == 'dawn':
            required.append('Dawn ready')
        for mark in required:
            if mark not in proof:
                raise RuntimeError('Missing startup evidence for ' + mark)
        match = re.search(r'\s' + pid + r'\s+(\d+) I Prism\s*: stereo=1 ', proof)
        if not match:
            raise RuntimeError('No first stereo submission')
        with (dest / 'eyes.png').open('wb') as out:
            subprocess.run(['adb', 'exec-out', 'screencap', '-p'], stdout=out, check=True)
        seconds = 36 if half else 60
        with (dest / 'profile.log').open('w') as log:
            command = f'sleep 12; /data/local/tmp/go4-count {match[1]} 10'
            with subprocess.Popen(['adb', 'shell', command], stdout=log, stderr=log) as proc:
                bench.CLIENTS['pixel'] = PACKAGES['pixel']
                bench.collect(pkg, hz, dest, seconds)
                if proc.wait(timeout=8):
                    raise RuntimeError('Counter helper failed')
        return bench.analyze(dest, hz, seconds)
    finally:
        shell('am force-stop', pkg)
        for key, value in previous.items():
            shell('setprop ' + key + ' ' + shlex.quote(value))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--only', choices=MATRIX, action='append')
    parser.add_argument('--output', type=Path, default=Path('runs'))
    parser.add_argument('--inner', type=int, default=320,
                        choices=(320, 352, 384, 416, 448, 512, 640, 768, 1024),
                        help='per-eye scene width in pixels (1024 disables fixed foveation)')
    parser.add_argument('--lighting', action='store_true',
                        help='require the dual-light, six-tap SSGI and analytic volume startup marker')
    args = parser.parse_args()
    if shell('getprop ro.product.device') != 'pacific' or shell('id -u') != '0':
        parser.error('Requires a Pacific development headset and root ADB')
    if shell('getprop sys.hmt.mounted') != '1':
        parser.error('Wake and mount the headset before running')
    shell('test -x /data/local/tmp/go4-count')
    for name in args.only or MATRIX:
        print(measure(name, args.output, args.inner, args.lighting), flush=True)


if __name__ == '__main__':
    main()
