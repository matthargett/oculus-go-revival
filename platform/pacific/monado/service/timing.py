#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read the optional PacificM compositor diagnostics, one output row per mode and window."""
import argparse
from collections import namedtuple, defaultdict
import json
import math
from pathlib import Path
import re
from statistics import median

W = namedtuple('Warp', 'mode system number layers source warp fast tracked ok '
               'pose target desired submit queued done gpu status acquire latch first present')
A = namedtuple('Predict', 'mode client before after display')
F = namedtuple('Fence', 'mode client display before after scheduled')
P = namedtuple('App', 'client predicted wake woke begin delivered gpu display')
SCAN = 13_903_800


def stats(values):
    """Milliseconds at median, p95 and maximum."""
    seq = sorted(values)
    if seq:
        return [round(t / 1e6, 3) for t in (median(seq), seq[math.ceil(len(seq) * .95)-1], seq[-1])]


def read_log(log):
    groups, requests, waits = [], [], []
    window = 0
    for line in log.splitlines():
        if 'PacificM window ' in line:
            window += 1
            continue
        m = re.search(r'\bPacificM ([WAF]) (.*)', line)
        if not m:
            continue
        kind = m[1]
        try:
            event = dict(W=W, A=A, F=F)[kind](*map(int, m[2].split()))
        except (TypeError, ValueError) as exc:
            raise ValueError(f'invalid {kind} row') from exc
        if kind == 'A':
            requests.append(event)
        elif kind == 'F':
            waits.append(event)
        else:
            if not groups or groups[-1][:2] != (window, event.mode):
                groups.append((window, event.mode, []))
            rows = groups[-1][2]
            if rows and (event.system <= rows[-1].system or event.pose <= rows[-1].pose):
                raise ValueError('reordered timestamps or missing window boundary')
            rows.append(event)
    if not groups:
        raise ValueError('no PacificM warp records')
    return groups, requests, waits


def read_sf(text, use_desired=False):
    """Map exact acquire or desired timestamps to a unique BLAST present, never by time proximity."""
    refs = defaultdict(set)
    layer = None
    for line in text.splitlines():
        if line.startswith('SURFACE '):
            m = re.fullmatch(r'SURFACE \S+ SurfaceView\[Monado\]\(BLAST\)#(\d+)\s*', line)
            layer = m[1] if m else None
        elif layer and re.fullmatch(r'\d+\s+\d+\s+\d+\s*', line):
            desired, present, ready = map(int, line.split())
            if 0 < ready <= present < 2**62:
                refs[desired if use_desired else ready].add((layer, present, ready))
    return {t: next(iter(entries))[1:] for t, entries in refs.items() if len(entries) == 1}


def app_events(log):
    frames, offsets = [], {}
    for line in log.splitlines():
        m = re.search(r'\bPacificM ([PT]) (.*)', line)
        if not m:
            continue
        values = list(map(int, m[2].split()))
        if m[1] == 'P':
            frames.append(P(*values))
        else:
            pose, correction = values
            if pose in offsets or not 0 <= correction <= 32000000:
                raise ValueError('duplicate pose or invalid offset')
            offsets[pose] = correction
    return frames, offsets


def summarize(window, mode, rows, requests, waits, refs, deadlines, app, offsets, sf_only):
    delivered = []
    active = [w for w in rows if w.layers and w.source > 0]
    first, last = active[0].pose, active[-1].pose
    req = [a for a in requests if a.mode == mode and first <= a.before <= last]
    gpu = [f for f in waits if f.mode == mode and first <= f.before <= last]
    work = [p for p in app if first <= p.predicted <= last]
    matches = via_desired = 0
    for w in active:
        if not w.ok:
            continue
        # The guest Vulkan WSI uses VK_GOOGLE_display_timing. Upstream
        # sets desiredPresentTime to desired_present_time_ns minus 0.5 ms.
        direct = refs.get(w.acquire) if w.status == 0 else None
        scheduled = deadlines.get(w.desired-500000)
        if direct and scheduled and direct != scheduled:
            raise ValueError('conflicting SF histories')
        if scheduled and w.status == 0 and w.acquire > 0 and scheduled[1] != w.acquire:
            raise ValueError('conflicting acquire histories')
        if w.status and not scheduled:
            continue
        via_desired += bool(scheduled and not direct)
        present, ready = direct or scheduled or (0, w.acquire)
        if w.status:
            w = w._replace(acquire=ready, present=0, latch=0, first=0)
        if present and 0 < w.present < 2**62 and w.present != present:
            raise ValueError('conflicting present histories')
        if sf_only and not present:
            continue
        matches += bool(present)
        present = present or w.present
        if not 0 < w.pose <= present < 2**62:
            continue
        if delivered and present <= delivered[-1].present:
            raise ValueError('present timestamps are not advancing')
        delivered.append(w._replace(present=present))
    n = len(delivered)
    # Partial SF coverage cannot tell a missed frame from an unsampled
    # interval. Count cadence only over adjacent renderer IDs.
    adjacent = [(a, b) for a, b in zip(delivered, delivered[1:]) if a.system + 1 == b.system]
    changes = sum(a.source != b.source for a, b in adjacent)
    span = sum(b.present - a.present for a,b in adjacent) / 1e9
    holes = sum(max(0, b.system-a.system-1) for a, b in zip(rows, rows[1:]))
    timing = dict(
        pose_to_submit=stats(w.submit-w.pose for w in active if w.submit >= w.pose > 0),
        submit_to_present_return=stats(w.queued-w.submit for w in active if w.queued >= w.submit > 0),
        submit_to_idle=stats(w.done-w.submit for w in active if w.done >= w.submit > 0),
        warp_gpu=stats(w.gpu for w in active if w.gpu > 0),
        scan_interval=stats(b.present-a.present for a,b in adjacent),
        planned_sleep=stats(p.wake - p.predicted for p in work),
        wake_delay=stats(p.woke - p.wake for p in work),
        client_pre_begin=stats(p.begin - p.woke for p in work),
        client_begin_to_delivery=stats(p.delivered - p.begin for p in work),
        delivery_to_gpu_done=stats(p.gpu - p.delivered for p in work),
        tracked_offset=stats(offsets[w.pose] for w in delivered if w.pose in offsets),
        corrected_error=stats(w.present-w.target-offsets[w.pose] for w in delivered if w.pose in offsets),
        prediction_lead=stats(a.display-a.after for a in req),
        target_to_present=stats(w.present-w.target for w in delivered),
        pose_to_present=stats(w.present-w.pose for w in delivered),
        pose_to_acquire=stats(w.acquire-w.pose for w in delivered if w.acquire > 0),
        acquire_to_latch=stats(w.latch-w.acquire for w in delivered if min(w.acquire,w.latch)>0),
        latch_to_present=stats(w.present-w.latch for w in delivered if w.latch > 0),
        app_fence_wait=stats(f.after-f.before for f in gpu),
        scheduled_after_wait=stats(f.scheduled-f.after for f in gpu),
        prediction_gate=stats(a.after-a.before for a in req))
    return dict(window=window, mode=mode, first_pose_ns=first, last_pose_ns=last, rows=len(rows),
                active=len(active), system_gaps=holes, submitted=sum(w.ok for w in active),
                gpu_durations=sum(w.gpu > 0 for w in active), app_fence_waits=len(gpu),
                app_work=len(work), corrected=sum(offsets.get(w.pose, 0)>0 for w in delivered),
                app_predictions=len(req), prediction_stalls=sum(a.after-a.before > 100000 for a in req),
                presented=n, sf_matches=matches, sf_via_desired=via_desired, unavailable=len(active)-n, span_s=round(span, 4),
                paired_intervals=len(adjacent), display_hz=round(len(adjacent)/span, 3) if span else None,
                source_hz=round(changes/span, 3) if span else None,
                missing_scans=sum(max(0,round((b.present-a.present)/SCAN)-1) for a,b in adjacent),
                reused=sum(a.source==b.source for a,b in adjacent),
                tracked_rewarps=sum(a.source==b.source and b.warp and b.tracked for a,b in adjacent),
                tracked=sum(w.tracked for w in delivered), fast=sum(w.fast for w in delivered),
                timing_ms=timing)


def report(log, sf='', start_ns=0, end_ns=2**63-1, trim_ms=0, sf_only=False):
    groups, requests, waits = read_log(log)
    app, offsets = app_events(log)
    refs = read_sf(sf)
    deadlines = read_sf(sf, use_desired=True)
    for window, mode, rows in groups:
        first = next((w.pose for w in rows if w.layers and w.source > 0), None)
        if first is None:
            continue
        selected = [w for w in rows if max(first+trim_ms*1000000, start_ns) <= w.pose <= end_ns]
        if any(w.layers and w.source > 0 for w in selected):
            yield summarize(window, mode, selected, requests, waits, refs, deadlines, app, offsets, sf_only)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--sf', type=Path)
    parser.add_argument('--start-ns', type=int, default=0)
    parser.add_argument('--end-ns', type=int, default=2**63-1)
    parser.add_argument('--trim-ms', type=int, default=0)
    parser.add_argument('--sf-only', action='store_true')
    opt = parser.parse_args()
    if opt.sf_only and not opt.sf:
        parser.error('--sf-only needs --sf')
    for item in report(opt.log.read_text(errors='replace'), opt.sf.read_text() if opt.sf else '',
                       opt.start_ns, opt.end_ns, opt.trim_ms, opt.sf_only):
        print(json.dumps(item))
