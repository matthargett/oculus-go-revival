# SPDX-License-Identifier: BSD-3-Clause
import unittest

from dawn_overlap import overlap
from dawn_submit import CALL


def example():
    events = [dict(name='thread_name', args={'name': 'CrGpuMain'}, tid=5)]
    lines = []

    def event(name, tid, ts, dur):
        events.append(dict(name=name, tid=tid, pid=1, ts=ts, dur=dur))

    for base in (1000, 2000, 3000):
        event('ExecuteRAFCallbacks', 6, base, 100)
        event('requestAnimationFrame', 6, base+80, 10)
        event(CALL, 5, base+110, 200)
        event(CALL, 5, base+330, 20)
        event(CALL, 5, base+380, 50)
        event('xrEndFrame', 7, base+500, 100)
        event('xrWaitFrame', 7, base+660, 40)
        event('OpenXrRenderLoop::SendFrameData', 7, base+800, 10)
        for ph, offset in [('b', 105), ('e', 620)]:
            events.append(dict(name='DelayedGetFrameData', tid=7, pid=1, ts=base+offset,
                               ph=ph, id2={'local': 5}))
        for offset in [120, 260, 390, 520]:
            owner = 'OpenXrRenderLoo-7' if offset == 520 else 'CrGpuMain-5'
            q = base+offset
            for stage, t in [('queued', q), ('submitted', q+1),
                             ('retired', base+1150 if offset == 520 else q+2)]:
                lines.append(f' {owner} [000] ...1 {t/1e6:.6f}: adreno_cmdbatch_{stage}: '
                             f'ctx=1 ctx_prio=8 ts={q} start=1 retire=20 rb_id=2')
    event('ExecuteRAFCallbacks', 6, 4000, 100)
    return events, lines


class OverlapTests(unittest.TestCase):
    def test_early_callback_late_draw(self):
        result = overlap(*example(), (500, 4300))
        self.assertEqual(result['queued_inside_end'], 3)
        ms = result['ms']
        self.assertEqual(ms['request_minus_end']['negative'], 3)
        self.assertEqual(ms['delayed_get_frame']['mean'], .515)
        self.assertEqual(ms['wait_minus_end']['mean'], .06)
        self.assertEqual(ms['callback_minus_prior_xr_retire']['negative'], 2)
        self.assertEqual(ms['draw_queue_minus_prior_xr_retire']['mean'], .11)

    def test_no_join_across_ambiguous_cycle(self):
        for name in ['requestAnimationFrame', 'DelayedGetFrameData', CALL]:
            events, lines = example()
            duplicate = next(e for e in events if e['name'] == name and 2000 <= e['ts'] < 3000)
            if name == CALL:
                events.remove(duplicate)
            else:
                events.append(duplicate)
            result = overlap(events, lines, (500, 4300))
            self.assertEqual(result['complete'], 2)
            self.assertNotIn('draw_queue_minus_prior_xr_retire', result['ms'])

    def test_reject_separate_renderer(self):
        events, lines = example()
        events[-1]['tid'] = 100
        with self.assertRaises(ValueError):
            overlap(events, lines, (500, 4300))
