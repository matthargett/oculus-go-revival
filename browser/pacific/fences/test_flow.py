# SPDX-License-Identifier: BSD-3-Clause
import unittest

from flow import WALL, cycles, nested, thread_costs


def event(name, us, phase='X'):
    return dict(ts=us, pid=1, tid=2, ph=phase, name=name, id2={'local': 4}, dur=10)


def interval(ctx, submit, retire, start, stop, ring, priority):
    def row(stage, us):
        return (f'worker-7 [001] ...1 1.{us:06}: adreno_cmdbatch_{stage}: '
                f'ctx={ctx} ctx_prio={priority} ts=1 inflight=1 '
                f'start={start} retire={stop} rb_id={ring}')
    return [row('submitted', submit), row('retired', retire)]


class TestFlow(unittest.TestCase):
    def test_whole_cpu_events(self):
        meta = dict(name='thread_name', pid=1, tid=2, args=dict(name='CrGpuMain'))
        data = [meta, event('xrWaitFrame', 10), event('xrWaitFrame', 40),
                event('xrWaitFrame', 90), dict(event('WebGPU', 5), tdur=3),
                dict(event('WebGPU', 35), tdur=4), dict(event('WebGPU', 85), tdur=6)]
        result, = thread_costs(data)
        self.assertEqual(result['count'], 1)
        self.assertEqual(result['cpu_ms'], .002)
        self.assertEqual(result['off_cpu_ms'], .003)

    def test_cycle(self):
        token = 'OpenXrRenderLoop::WaitSyncToken'
        rows = [event('xrWaitFrame', 10), event('GetInputState', 20),
                event('GetViewerPose', 30), event('OpenXrRenderLoop::SendFrameData', 40),
                event('requestAnimationFrame', 50), event(token, 70, 'b'),
                event(token, 90, 'e'), event('xrEndFrame', 100), event('xrWaitFrame', 120)]
        d = cycles(rows)['ms']
        self.assertAlmostEqual(sum(d[key]['mean'] for key in WALL), d['cycle']['mean'])
        self.assertEqual(d['raf_token']['mean'], .01)
        for invalid in (rows[:-1], rows[1:], rows + [rows[1]], rows + [dict(rows[0], tid=8)]):
            with self.assertRaises(ValueError):
                cycles(invalid)
        rows[6]['id2']['local'] = 7
        with self.assertRaises(ValueError):
            cycles(rows)

    def test_two_clocks_and_union(self):
        outer = interval(1, 1000, 5000, 100, 76900, 2, 8)
        for inner in (interval(2, 1, 500, 120, 300, 1, 4),     # earlier epoch
                      interval(2, 1500, 2000, 120, 300, 2, 8), # same ring
                      interval(2, 1500, 2000, 50, 300, 1, 4)): # partial
            self.assertEqual(nested(outer + inner, [0, 2000000], 1)[0]['nested'], 0)
        a = interval(2, 1500, 2200, 1000, 20200, 1, 4)
        b = interval(3, 2000, 2600, 10600, 29800, 0, 0)
        d = nested(outer + a + b, [0, 2000000], 1)[0]
        self.assertEqual(d['nested'], 1)
        self.assertEqual(d['nested_ms_per_token'], 1.5)
        self.assertEqual(d['residual_ms_per_token'], 2.5)
