#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check that a profile holds the code that matters and that a build used it.

  check_profile.py hot  --profdata LLVM_PROFDATA --profile P [--probe WORD ...]
  check_profile.py used --out OUT_DIR --ninja NINJA --profile P [--source FILE ...]

hot lists, for each probe word, how many executed functions have the word in
their name and which ran most. Names are mangled, so a probe matches namespace,
class and file names without regard to case.

used recompiles a few sources of a finished pgo-use or official build to LLVM
IR, with the commands ninja holds for them and with the three warnings switched
back on that Chromium silences for profile builds. It reports whether the
command names the expected profile, how many functions got an entry count from
it, and how many the compiler found out of date or missing in it. It writes
only to a temporary directory.
"""
import argparse
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

PROBES = ('dawn', 'openxr', 'xrframe', 'xrsession', 'webgpu', 'wasm')

# Paths relative to the Chromium src directory. All exist at the pins.
SOURCES = (
    'third_party/dawn/src/dawn/native/Device.cpp',
    'third_party/dawn/src/dawn/native/vulkan/DeviceVk.cpp',
    'device/vr/openxr/openxr_render_loop.cc',
    'device/vr/openxr/openxr_api_wrapper.cc',
    'third_party/blink/renderer/modules/xr/xr_frame.cc',
    'third_party/blink/renderer/modules/xr/xr_frame_provider.cc',
    'third_party/blink/renderer/modules/webgpu/gpu_device.cc',
    'gpu/command_buffer/service/webgpu_decoder_impl.cc',
)

# Chromium adds these when chrome_pgo_phase == 2 (build/config/compiler/pgo/BUILD.gn).
SILENCERS = {'-Wno-backend-plugin', '-Wno-profile-instr-out-of-date', '-Wno-profile-instr-unprofiled'}
STALE = 'function control flow change detected (hash mismatch)'
MISSING = 'no profile data available for function'


def executed(lines):
    """Yield (name, largest counter) for each function with a counter above 0.

    lines is the output of llvm-profdata show --all-functions --counts.
    """
    name = None
    for line in lines:
        if line.startswith('  ') and not line.startswith('   ') and line.rstrip().endswith(':'):
            name = line.strip()[:-1]
        elif name and line.lstrip().startswith('Block counts:'):
            largest = max((int(n) for n in re.findall(r'\d+', line)), default=0)
            if largest > 0:
                yield name, largest
            name = None


def hot(profdata, profile, probes, top, out=sys.stdout):
    """Print the probe table. Return {probe: number of executed functions}."""
    found = {probe: [] for probe in probes}
    total = 0
    with subprocess.Popen([str(profdata), 'show', '--all-functions', '--counts', str(profile)],
                          stdout=subprocess.PIPE, text=True) as show:
        for name, largest in executed(show.stdout):
            total += 1
            lowered = name.lower()
            for probe in probes:
                if probe in lowered:
                    found[probe].append((largest, name))
    if show.returncode:
        raise SystemExit(f'llvm-profdata show {profile} failed')
    print(f'{total} executed functions in {profile}', file=out)
    for probe in probes:
        rows = sorted(found[probe], reverse=True)
        print(f'{probe:14} {len(rows)} executed functions', file=out)
        for largest, name in rows[:top]:
            print(f'    {largest:16} {name}', file=out)
    return {probe: len(rows) for probe, rows in found.items()}


def rewrite(command, ir_path):
    """Turn a compile command into one that writes LLVM IR and warns about the profile."""
    tokens, result, skip = shlex.split(command), [], False
    saw_output = False
    for token in tokens:
        if skip:
            skip = False
            continue
        if token in SILENCERS or token in ('-Werror', '-MMD', '-MD'):
            continue
        if token == '-MF':
            skip = True
            continue
        if token == '-o':
            skip, saw_output = True, True
            result += ['-o', str(ir_path)]
            continue
        if token == '-c':
            result += ['-S', '-emit-llvm']
            continue
        result.append(token)
    if not saw_output or '-S' not in result:
        raise ValueError('not a compile command with -c and -o')
    return result + ['-Wno-error', '-mllvm', '-pgo-warn-missing-function']


def profile_flag(command):
    """Return the path given to -fprofile-use, or None."""
    for token in shlex.split(command):
        if token.startswith('-fprofile-use='):
            return token.split('=', 1)[1]
    return None


def entry_counts(ir_text):
    """Return (functions defined, functions with an entry count above 0)."""
    counts = {number: int(value) for number, value in
              re.findall(r'^!(\d+) = !\{!"function_entry_count", i64 (\d+)\}', ir_text, re.M)}
    defined = executed_count = 0
    for line in ir_text.splitlines():
        if line.startswith('define '):
            defined += 1
            ref = re.search(r'!prof !(\d+)', line)
            if ref and counts.get(ref.group(1), 0) > 0:
                executed_count += 1
    return defined, executed_count


def find_command(ninja, out_dir, source, targets):
    """Return the compile command of the object built from source, or None."""
    stem = Path(source).stem
    for target in targets:
        if Path(target).stem != stem or not target.endswith('.o'):
            continue
        done = subprocess.run([str(ninja), '-C', str(out_dir), '-t', 'commands', '-s', target],
                              capture_output=True, text=True)
        for command in done.stdout.splitlines():
            if any(token.endswith(source) for token in shlex.split(command)):
                return command
    return None


def used(ninja, out_dir, profile, sources, out=sys.stdout):
    """Print one row per source. Return the number of sources that fail the check.

    A source fails when it has no object, was compiled without the profile or
    with another one, has a function the compiler found out of date in the
    profile, or has no function with an entry count. Functions missing from
    the profile are counted and do not fail the source.
    """
    out_dir = Path(out_dir).resolve()
    listing = subprocess.run([str(ninja), '-C', str(out_dir), '-t', 'targets', 'all'],
                             capture_output=True, text=True)
    if listing.returncode:
        raise SystemExit(f'ninja could not list the targets of {out_dir}: {listing.stderr.strip()}')
    targets = [line.split(':', 1)[0] for line in listing.stdout.splitlines() if ': ' in line]
    want = Path(profile).resolve() if profile else None
    bad = 0
    print(f'{"entry>0":>8} {"defined":>8} {"stale":>6} {"missing":>8}  source', file=out)
    with tempfile.TemporaryDirectory() as tmp:
        for index, source in enumerate(sources):
            command = find_command(ninja, out_dir, source, targets)
            if command is None:
                print(f'{"":>8} {"":>8} {"":>6} {"":>8}  {source}: no object in this build', file=out)
                bad += 1
                continue
            flag = profile_flag(command)
            if flag is None:
                print(f'{"":>8} {"":>8} {"":>6} {"":>8}  {source}: compiled without -fprofile-use', file=out)
                bad += 1
                continue
            notes = []
            if want and (out_dir / flag).resolve() != want:
                notes.append(f'reads {flag}, not {profile}')
            ir_path = Path(tmp) / f'{index}.ll'
            try:
                rewritten = rewrite(command, ir_path)
            except ValueError as error:
                print(f'{"":>8} {"":>8} {"":>6} {"":>8}  {source}: {error}', file=out)
                bad += 1
                continue
            done = subprocess.run(rewritten, cwd=out_dir, capture_output=True, text=True)
            if done.returncode or not ir_path.exists():
                last = (done.stderr.strip().splitlines() or ['no message'])[-1]
                print(f'{"":>8} {"":>8} {"":>6} {"":>8}  {source}: recompile failed: {last}', file=out)
                bad += 1
                continue
            stale, missing = done.stderr.count(STALE), done.stderr.count(MISSING)
            defined, with_count = entry_counts(ir_path.read_text(errors='replace'))
            if with_count == 0:
                notes.append('no function here ran in training')
            print(f'{with_count:8} {defined:8} {stale:6} {missing:8}  {source}'
                  + (': ' + '; '.join(notes) if notes else ''), file=out)
            bad += bool(notes or stale)
    return bad


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest='mode', required=True)
    h = sub.add_parser('hot')
    h.add_argument('--profdata', required=True)
    h.add_argument('--profile', required=True)
    h.add_argument('--probe', nargs='+', default=list(PROBES))
    h.add_argument('--top', type=int, default=10)
    u = sub.add_parser('used')
    u.add_argument('--out', required=True, help='build directory, for example src/out/PacificPgo')
    u.add_argument('--ninja', default='ninja')
    u.add_argument('--profile', help='profile the build should have read')
    u.add_argument('--source', nargs='+', default=list(SOURCES))
    a = parser.parse_args()
    if a.mode == 'hot':
        counts = hot(a.profdata, a.profile, [p.lower() for p in a.probe], a.top)
        empty = [probe for probe, count in counts.items() if count == 0]
        if empty:
            print('no executed function for: ' + ', '.join(empty))
            sys.exit(1)
    else:
        bad = used(a.ninja, a.out, a.profile, a.source)
        if bad:
            print(f'{bad} of {len(a.source)} sources need a look')
            sys.exit(1)


if __name__ == '__main__':
    main()
