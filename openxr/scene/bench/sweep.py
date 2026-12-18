#!/usr/bin/env python3
"""Collect or replay a Prism 60 Hz eye-size trial. Local captures only."""
import argparse
from contextlib import contextmanager
import os
import tempfile
import json
import math
import re
import shlex
import statistics
import subprocess
import time
from pathlib import Path

PACKAGES = {'pixel': 'org.gorevival.prism', 'gles': 'org.gorevival.prism.gles',
            'dawn': 'org.gorevival.prism.dawn'}
MIN_FPS = 59.4
BATCH = 60
NS = 10**9


def require(ok, why):
    if not ok:
        raise ValueError(why)


def verify(log, api, width, height, inner, legacy=False, center=None):
    def marker(text, count=1):
        require(log.count(text) == count, 'Expected %d occurrences of %s' % (count, text))

    marker('request=60 result=0 interval=1')
    marker('First stereo SubmitFrame2 accepted')
    marker('lighting=dual ssgi=6 volume=analytic')
    marker({ 'pixel': 'Vulkan 1.1 native multiview enabled mask=3',
             'gles': 'native GL_OVR_multiview2', 'dawn': 'Dawn ready' }[api])
    for eye in (0, 1):
        marker(f'eye={eye} texture={width}x{height} rect=(0.0000 0.0000 1.0000 1.0000)')
    if api == 'pixel':
        marker('client Marlin + shared EGL images')
        marker('Vulkan 1.1.87 Adreno')
        marker('EGL server wait queued')
        marker(f'Vulkan swapchain {width}x{height} x3 shared', 2)
        names = re.findall(r'Marlin bound VrApi texture=([1-9]\d*) immutable=[01] GL=0', log)
        require(len(names) == len(set(names)) == 6, 'Need six distinct shared textures')
    resolution = re.findall(r'\brender=(\d+)x(\d+)x2 resolve=(\d+)(?:x(\d+))? FFR=([01])\b', log)
    require(len(resolution) == 1, 'Missing or ambiguous scene dimensions')
    w, h, out, out_h, ffr = resolution[0]
    require(int(w) == (inner or width) and int(out) == width and
            (not out_h or int(out_h) == height), 'Unexpected scene size')
    shaded = (int(w), int(h))
    require(shaded[1] == (height * shaded[0] + width // 2) // width,
            'Wrong shading aspect ratio')
    require((int(ffr) == 0) == (shaded == (width, height)), 'Incorrect FFR marker')
    require(inner or shaded == (width, height), 'Unexpected reduction')
    extent = re.findall(r'\beye=(\d+)x(\d+) source=(\d+)x(\d+) center=([.\d]+)', log)
    if not legacy or extent:
        require(len(extent) == 1 and tuple(map(int, extent[0][:4])) == (width, height, *shaded),
                'Missing or inconsistent eye and scene extent')
        if center is not None:
            expected = 1 if int(ffr) == 0 else min(center / 100, .5 * shaded[0] / width)
            require(abs(float(extent[0][4]) - expected) <= .000501, 'Wrong center fraction')
    return dict(api=api, eye=[width, height], scene=list(shaded), ffr=bool(int(ffr)),
                center=float(extent[0][4]) if extent else None,
                scene_pixels_vs_1024=round(math.prod(shaded)/1024**2, 5),
                submitted_pixels_vs_1024=round(width*height/1024**2, 5),
                scene_pixels_vs_half_panel=round(math.prod(shaded)/(1280*1440), 5))


def parse(line):
    row = dict(pair.split('=', 1) for pair in line.split())
    result = {k: int(row[k]) for k in ('n', 'ns', 'throttled')}
    for k in ('hz', 'fps', 'stale', 'early', 'tears', 'render_ms', 'warp_ms', 'scan_ms'):
        result[k] = float(row[k])
        require(math.isfinite(result[k]) and result[k] >= 0, 'Bad VrApi ' + k)
    result['us'] = list(map(int, row['us'].split(',')))
    require(len(result['us']) == BATCH and min(result['us']) > 0, 'Bad interval batch')
    return result


def validate(data):
    for before, now in zip(data, data[1:]):
        require(now['n'] - before['n'] == BATCH, 'Missing or repeated batches')
        require(abs(sum(now['us'])*1000 - (now['ns'] - before['ns'])) <= 500*BATCH,
                'Inconsistent clock or damaged recording')


def boundary(data, start, duration):
    return next((i for i in range(start + 1, len(data))
                 if data[i]['ns'] - data[start]['ns'] >= duration * NS), None)


def analyze(data, monitor, seconds, warmup=10):
    require(len(data) >= 3 and seconds > 0 and warmup >= 1, 'Invalid capture or duration')
    validate(data)
    start = boundary(data, 0, warmup)
    require(start is not None, 'Missing warm-up')
    end = boundary(data, start, seconds)
    require(end is not None, 'Incomplete measurement')
    before, after = data[start], data[end]
    sample = data[start+1:end+1]
    require(all(r['hz'] == 60 for r in sample), 'VrApi rate mismatch')
    panel = [r for r in monitor if before['n'] <= r['n'] <= after['n']]
    require(panel and all(r['hz'] == 60 for r in panel), 'Panel sample missing or wrong')
    require(all(r['battery_c'] < 44 for r in panel), 'Battery too warm')
    periods = sorted(t for r in sample for t in r['us'])
    elapsed = (after['ns'] - before['ns']) / NS
    fps = len(periods)/elapsed
    # Count additional nominal periods. One 100 ms gap loses more opportunities
    # than a single 33 ms gap. A compensating short interval earns no credit.
    lost = sum(max(0, (dt * 60 + 499999)//1000000 - 1) for dt in periods)
    slots = len(periods) / (len(periods) + lost)
    dts = [(r['ns'] - p['ns']) / NS for r, p in zip(sample, data[start:end])]
    rates = [BATCH/dt for dt in dts]
    good = sum(rate >= MIN_FPS for rate in rates)
    windows = good/len(sample)
    # These are rate samples, not a stream of per-scanout counters.
    def stat(key):
        return statistics.mean(r[key] for r in sample)

    def pct(q):
        return periods[math.ceil(q*len(periods))-1]/1000

    guards = dict(fps=fps >= MIN_FPS, slots=slots >= .99, windows=windows >= .99,
                  stale=stat('stale') <= .6, tears=stat('tears') == 0,
                  thermal=not any(r['throttled'] for r in sample))
    busy = [int(r['gpu_busy'].split()[0]) for r in panel if re.fullmatch(r'\d+\s*%', r['gpu_busy'])]
    return dict(seconds=round(elapsed, 6), warmup_s=round((before['ns']-data[0]['ns'])/NS, 3),
                frames=len(periods), fps=round(fps, 4),
                p50_ms=pct(.50), p95_ms=pct(.95), p99_ms=pct(.99), max_ms=max(periods)/1000,
                over_25ms=sum(dt > 25000 for dt in periods),
                estimated_missed_slots=lost, slots_pct=round(100*slots, 4),
                windows=len(rates), windows_at_target=good, windows_pct=round(100*windows, 4),
                slowest_window_fps=round(min(rates), 4), stale_per_s=round(stat('stale'), 4),
                early_per_s=round(stat('early'), 4), tears_per_s=round(stat('tears'), 4),
                vrapi_app_fps=round(stat('fps'), 4), throttled_batches=sum(bool(r['throttled']) for r in sample),
                render_ms=round(stat('render_ms'), 3), warp_ms=round(stat('warp_ms'), 3),
                scan_ms=round(stat('scan_ms'), 3), panel_samples=len(panel),
                gpu_mhz=sorted({x['gpu_hz']/1e6 for x in panel}), gpu_busy_median_pct=statistics.median(busy) if busy else None,
                battery_c=[min(r['battery_c'] for r in panel), max(r['battery_c'] for r in panel)],
                gates=guards, passed=all(guards.values()), sustained=seconds >= 180 and all(guards.values()))


def shell(command):
    return subprocess.check_output(['adb', 'shell', command], text=True, timeout=15).strip()


def battery():
    value = int(shell('dumpsys battery | grep temperature').split()[-1])/10
    require(value < 44, f'Battery at {value} C, stopping')
    return value


def observe(n):
    lines = shell('cat /sys/class/graphics/fb0/dynamic_fps; cat /sys/class/kgsl/kgsl-3d0/gpuclk; '
                  'cat /sys/class/kgsl/kgsl-3d0/gpu_busy_percentage').splitlines()
    require(len(lines) == 3, 'Missing panel or GPU monitor readings')
    return dict(n=n, hz=int(lines[0]), gpu_hz=int(lines[1]), gpu_busy=lines[2], battery_c=battery())


def observe_quiet(n, pkg, pid):
    # One remote shell per sample. Avoid dumpsys and repeated logcat dumps.
    lines = shell(f'pidof {pkg}; echo; getprop sys.hmt.mounted; echo; '
                  'cat /sys/class/graphics/fb0/dynamic_fps /sys/class/kgsl/kgsl-3d0/gpuclk '
                  '/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage; echo; '
                  'cat /sys/class/power_supply/battery/temp').splitlines()
    lines = [line.strip() for line in lines if line.strip()]
    require(len(lines) == 6, f'Missing quiet monitor readings {lines!r}')
    require(lines[0] == pid, 'Client exited or restarted')
    require(lines[1] == '1', 'Headset no longer mounted')
    value = int(lines[5])/10
    require(value < 44, f'Battery at {value} C, stopping')
    return dict(n=n, hz=int(lines[2]), gpu_hz=int(lines[3]), gpu_busy=lines[4], battery_c=value)


@contextmanager
def stream(quiet):
    tags = ['Prism:I', 'GoPace:I', 'PacificXR:I', 'GoMarlin:I']
    if not quiet:
        yield lambda: shell('logcat -d -v threadtime -s ' + ' '.join(tags))
        return
    # Start before am start. pread keeps the writer's file offset unchanged.
    # Drop an incomplete trailing line until the next snapshot.
    with tempfile.TemporaryFile() as log:
        proc = subprocess.Popen(['adb', 'logcat', '-T', '1', '-v', 'threadtime', '-s', *tags],
                                stdout=log)
        try:
            def snapshot():
                require(proc.poll() is None, 'Logcat stream exited')
                fd = log.fileno()
                size = os.fstat(fd).st_size
                require(size < 64 << 20, 'Logcat output too large')
                return os.pread(fd, size, 0).rpartition(b'\n')[0].decode(errors='replace')
            time.sleep(.3)
            yield snapshot
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


def save(path, item):
    path.write_text(json.dumps(item, indent=2, allow_nan=False) + '\n')


def capture(args):
    pkg = PACKAGES[args.api]
    props = {'debug.go.hz': 60, 'debug.go.divisor': 1, 'debug.go.ffr': args.inner,
             'debug.go.eye': args.eye, 'debug.go.eye_height': args.height, 'debug.go.center': args.center}
    require(shell('getprop ro.product.device') == 'pacific', 'Select a Pacific headset')
    require(shell('getprop sys.hmt.mounted') == '1', 'Keep headset awake and mounted')
    quiet = getattr(args, 'quiet', False)
    if quiet:
        value = int(shell('cat /sys/class/power_supply/battery/temp')) / 10
        require(value < 44, f'Battery at {value} C, stopping')
    else:
        battery()
    previous = {name: shell('getprop ' + name) for name in props}
    args.out.mkdir(parents=True)
    save(args.out/'requested.json', props)
    save(args.out/'collection.json', dict(
        quiet=quiet, monitor_interval_s=8 if quiet else 4,
        seconds=args.seconds, warmup=args.warmup, screen=args.screen))
    try:
        shell('am force-stop ' + pkg)
        for name, value in props.items():
            shell(f'setprop {name} {value}')
        with stream(quiet) as snapshot:
            return trial(args, pkg, snapshot, quiet)
    finally:
        cmd = ['am force-stop ' + pkg]
        cmd.extend('setprop ' + k + ' ' + shlex.quote(v) for k, v in previous.items())
        shell('; '.join(cmd))


def trial(args, pkg, snapshot, quiet):
    checked = False
    shell('am start -W -n ' + pkg + '/android.app.NativeActivity')
    time.sleep(4)
    pid = shell('pidof ' + pkg)
    require(pid.isdecimal(), 'Client failed startup')
    out = args.out
    pattern = re.compile(r'\s' + pid + r'\s+\d+\s+[IEW]\s')
    seen = {}
    rows, monitor = [], []
    began = time.monotonic()
    until = began + args.seconds + args.warmup + 80
    proof = None
    while time.monotonic() < until:
        log = snapshot()
        lines = [x for x in log.splitlines() if pattern.search(x)]
        if not proof:
            startup = '\n'.join(x for x in lines if ' us=' not in x)
            (out/'scene.log').write_text(startup + '\n')
            if 'First stereo SubmitFrame2 accepted' not in startup and time.monotonic() - began < 10:
                time.sleep(1)
                continue
            proof = verify(startup, args.api, args.eye, args.height, args.inner, center=args.center)
            print(json.dumps(proof), flush=True)
            if args.screenshot:
                with (out/'eyes.png').open('wb') as dst:
                    subprocess.run(['adb', 'exec-out', 'screencap', '-p'], stdout=dst, check=True, timeout=8)
        if not quiet:
            require(shell('pidof ' + pkg) == pid, 'Client exited or restarted')
            require(shell('getprop sys.hmt.mounted') == '1', 'Headset no longer mounted')
        with (out/'frames.log').open('a') as dst:
            for line in lines:
                match = re.search(r'\bI GoPace\s*:\s*(n=\d+ .*)', line)
                if not match:
                    continue
                raw = match[1]
                row = parse(raw)
                n = row['n']
                if n in seen:
                    require(seen[n] == raw, 'Client restarted pacing')
                    continue
                seen[n] = raw
                rows.append(row)
                print(raw, file=dst)
        if not rows:
            require(time.monotonic() - began < 25, 'No GoPace returns')
            time.sleep(2)
            continue
        validate(rows)
        last = rows[-1]
        panel = observe_quiet(last['n'], pkg, pid) if quiet else observe(last['n'])
        monitor.append(panel)
        save(out/'monitor.json', monitor)
        start = boundary(rows, 0, args.warmup)
        if start is None:
            print('warming', last['n'], panel, flush=True)
        else:
            require(panel['hz'] == 60, 'Panel mode changed')
            elapsed = (last['ns'] - rows[start]['ns']) / NS
            fps = ((last['n'] - rows[start]['n'])/elapsed if elapsed else 0)
            print(f'{elapsed:.1f}s {fps:.2f} fps, last stale {last["stale"]}/s, {panel}', flush=True)
            if args.screen and not checked and elapsed >= args.screen:
                checked = True
                screen = analyze(rows, monitor, args.screen, args.warmup)
                save(out/'screen.json', {**proof, **screen})
                # Stop gross misses only. Near-threshold samples need full runs.
                if (screen['fps'] < 58 or screen['slots_pct'] < 97 or screen['stale_per_s'] > 3 or
                        not screen['gates']['thermal']):
                    return {**proof, **screen, 'screened_out': True}
            if elapsed >= args.seconds:
                return {**proof, **analyze(rows, monitor, args.seconds, args.warmup)}
        time.sleep(8 if quiet else 4)
    raise ValueError('Timed out')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--api', choices=PACKAGES, default='pixel')
    parser.add_argument('--eye', type=int, required=True, help='per-eye swapchain width')
    parser.add_argument('--height', type=int, help='per-eye swapchain height. Default is square')
    parser.add_argument('--inner', type=int, default=0, help='shading width. 0 shades the entire swapchain')
    parser.add_argument('--center', type=int, default=16)
    parser.add_argument('--seconds', type=int, default=180)
    parser.add_argument('--warmup', type=int, default=10)
    parser.add_argument('--screen', type=int, default=0, help='stop gross failures at this many measured seconds')
    parser.add_argument('--quiet', action='store_true', help='one logcat stream and one monitor shell every 8 s')
    parser.add_argument('--screenshot', action='store_true', help='keep a private warmup capture')
    parser.add_argument('--analyze', action='store_true', help='replay existing capture without accessing ADB')
    parser.add_argument('--legacy', action='store_true', help='replay dual-light captures without extent line')
    args = parser.parse_args()
    if args.height is None:
        args.height = args.eye
    if (any(size < 320 or size > 2560 or size % 16 for size in (args.eye, args.height))
            or args.inner and (not 320 <= args.inner <= args.eye or args.inner % 16)
            or args.warmup < 5 or args.seconds < 8 or not 0 <= args.center <= 80
            or args.screen and not 8 <= args.screen < args.seconds or args.legacy and not args.analyze):
        parser.error('Check sizes, timing and --legacy usage')
    if args.analyze:
        meta = verify((args.out/'scene.log').read_text(), args.api, args.eye, args.height, args.inner, args.legacy, args.center)
        rows = list(map(parse, (args.out/'frames.log').read_text().splitlines()))
        monitor = json.loads((args.out/'monitor.json').read_text())
        result = {**meta, **analyze(rows, monitor, args.seconds, args.warmup)}
    else:
        result = capture(args)
        save(args.out/'result.json', result)
    print(json.dumps(result, allow_nan=False))


if __name__ == '__main__':
    main()
