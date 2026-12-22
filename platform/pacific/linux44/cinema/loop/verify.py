#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check independent channel identity and software receive timing."""
from pathlib import Path
import argparse
import math
import re

RATE = 48000
FRAMES = 12 * RATE
COUNT = 12

def need(ok, msg):
    if not ok:
        raise ValueError(msg)

def one(regex, text):
    rows = re.findall(regex, text, re.M)
    need(len(rows) == 1, 'expected one match for '+regex)
    return rows[0]

def timing(log, start, observations):
    # Cinema brackets AudioTrack.play between the first decoded video buffer
    # and its submission. Both timestamps are relative to the same origin.
    # ready_ms starts after that origin, so it can tighten the lower bound.
    pattern = (r'^PacificCinema stream ready_ms=([\d.]+) prime_frames=\d+\s*$'
               r'(?:(?!^PacificCinema stream ready_ms=).)*?'
               r'^PacificCinema movie first_submit open_ns=(\d+) input_us=\d+ frame=0 pts_us=0 '
               r'output_us=(\d+) release_us=(\d+) ')
    candidates = []
    for ready, origin, output, release in re.findall(pattern, log, re.M | re.S):
        origin = int(origin)
        if start <= origin < observations[0]:
            earliest = origin + max(int(output)*1000, round((float(ready)-0.05)*1e6))
            latest = origin + (int(release)+1)*1000
            candidates.append((earliest, latest))
    need(len(candidates) == 1, 'cannot isolate matching Cinema launch')
    early, late = candidates[0]
    need(early <= late, 'invalid playback bounds')
    ordered = sorted(observations)
    for percentile in (50, 95):
        epoch = ordered[math.ceil(len(ordered)*percentile/100)-1]
        print('Nominal playback to submix read p%d %.3f to %.3f ms'
              % (percentile, (epoch-late)/1e6, (epoch-early)/1e6))

def verify(text, cinema=None):
    need('finished exit=0 signal=0' in text and 'PASS software Cinema stereo submix' in text,
         'clean software capture exit required')
    need('Status: ok' in text and 'android.intent.action.MAIN' in text and
         'android.intent.category.LAUNCHER' in text and
         re.search(r'^Activity: org\.gorevival\.cinema14/(?:org\.gorevival\.cinema14)?\.Cinema\s*$',
                   text, re.M), 'normal Cinema launch required')
    header = one(r'^movie source=REMOTE_SUBMIX rate=48000 channels=2 frames=(\d+) '
                 r'startNs=(\d+) elapsedMs=(\d+) maxPollUs=(\d+) '
                 r'nonzeroL=(\d+) nonzeroR=(\d+) different=(\d+)$', text)
    frames, start, elapsed, poll, left, right, diff = map(int, header)
    need(frames == FRAMES and start > 0 and elapsed > 0 and 0 < poll <= (elapsed+1)*1000,
         'invalid capture extent')
    need(0 < left <= frames and 0 < right <= frames and 12000 < diff <= frames,
         'empty channel or insufficient stereo')
    rows = re.findall(r'^movie marker=(\d+) ref=(\d+) frame=(\d+) offset=(-?\d+) readNs=(\d+) '
                      r'left=([\d.]+) right=([\d.]+) crossed=([-\d.]+)/([-\d.]+)$', text, re.M)
    need(len(rows) == COUNT == text.count('movie marker='), 'missing or excess markers')
    offsets, strengths, observations = [], [], []
    last_frame, last_read = -1, start
    for k, row in enumerate(rows):
        index, ref, frame, offset, read = map(int, row[:5])
        l, r, lr, rl = map(float, row[5:])
        need(index == k and 24000*k+480 <= ref < 24000*(k+1)-640 and
             (ref-24000*k-480)%64 == 0, 'wrong reference')
        need(last_frame < frame <= FRAMES-640 and frame-ref == offset and
             last_read <= read <= start+(elapsed+1)*1000000, 'bad marker positions')
        need(.90 <= min(l, r) and max(l, r) <= 1 and min(lr, rl) >= -1 and
             min(l-lr, r-rl) >= .05998, 'wrong channel or weak match')
        last_frame, last_read = frame, read
        offsets.append(offset)
        strengths.append(min(l, r))
        observations.append(read-ref*1e9/RATE)
    gaps = [abs(a-b) for a, b in zip(offsets, offsets[1:]) if a != b]
    summary = one(r'^movie matches=(\d+) total=(\d+) slips=(\d+) maxSlipFrames=(\d+)$', text)
    need(list(map(int, summary)) == [COUNT, COUNT, len(gaps), max(gaps, default=0)],
         'inconsistent slip counts')
    print('Stereo patches %d/%d, minimum correlation %.5f, spacing changes %d, maximum %d frames'
          % (COUNT, COUNT, min(strengths), len(gaps), max(gaps, default=0)))
    if not gaps and cinema is not None:
        timing(cinema, start, observations)
    if gaps:
        print('Inconsistent spacing, no stable software time estimate')
    return len(gaps)

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('shell_log', type=Path)
    p.add_argument('cinema_log', type=Path, nargs='?')
    args = p.parse_args()
    verify(args.shell_log.read_text(),
           args.cinema_log.read_text(errors='replace') if args.cinema_log else None)
