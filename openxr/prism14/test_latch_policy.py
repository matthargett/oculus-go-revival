# SPDX-License-Identifier: GPL-3.0-only
import unittest
from latch_policy import analyze, reason, TRY, DENY
from test_fence import A, B, D, M, sample, LAYER


def trial(*events):
    log, timeline, trace = sample()
    lines = trace.splitlines()
    starts = [i for i,x in enumerate(lines) if 'B|10|commit ' in x]
    def line(i, s):
        return (f'surfaceflinger-10 [001] ...1 0.{D+15*M+i:09d}: tracing_mark_write: '
                + s[0] + '|10|' + s[1:])
    lines[starts[1]+1:starts[1]+1] = [line(i,s) for i,s in enumerate(events, 1)]
    return analyze('\n'.join(lines), log, timeline, True)


class LatchTest(unittest.TestCase):
    def test_exact_mask(self):
        result = trial('IisSimpleBufferUpdate: false [has denied flags 0x100000000000]',
                       'B'+DENY+LAYER)
        self.assertEqual(result['target_rejections'], {'denied_0x100000000000':1})
        g, = result['gaps']
        self.assertEqual(g['last_intervening'], {'denied_0x100000000000':1})
        self.assertTrue(g['pending'])
        self.assertEqual(g['ready_minus_latch_group_ms'], 8.5)
        self.assertEqual(g['estimated_slot_minus_ready_ms'], -2.096)
        self.assertEqual(g['post'], 2)
        self.assertEqual(result['target_candidate_commits'], 0)

    def test_combined_mask(self):
        name = 'isSimpleBufferUpdate: false [has denied flags 0x100000000040]'
        self.assertEqual(reason(name),'denied_0x100000000040')

    def test_rejection_without_adjacent_reason(self):
        result = trial('IshouldLatchUnsignaled: false (numStates=3)',
                       'B'+DENY+'unrelated', 'B'+DENY+LAYER)
        self.assertEqual(result['target_rejections'], {'reject_without_cause':1})
        self.assertEqual(result['markers']['other_rejection'], 1)

    def test_attempt_veto_and_backpressure(self):
        result = trial('B'+TRY+LAYER, 'Bfence unsignaled','BhasPendingBuffer '+LAYER)
        self.assertEqual(result['candidate_and_global_veto'], 1)
        self.assertEqual(result['candidate_and_target_latch'], 0)
        self.assertEqual(result['markers']['backpressure'], 1)
        self.assertFalse(result['target_rejections'])

    def test_report_raw_candidate_separately(self):
        log, timeline, trace = sample()
        m = f'B|10|latchBuffers'
        trace = trace.replace(m,'B|10|'+TRY+LAYER,1)
        # Keep the target marker for this transaction.
        early = A._replace(ready=A.latch+M)
        def row(f):
            return ' '.join(map(str,f))
        result = analyze(trace, log.replace(row(A),row(early)),
                         timeline.replace(str(A.ready),str(early.ready)),True)
        self.assertEqual(result['candidate_and_target_latch'], 1)
        self.assertEqual(result['candidate_and_native_latch_before_ready'], 1)
        self.assertEqual(result['native_latch_before_ready'], 1)

    def test_per_frame_and_global_reasons(self):
        for msg, tag in [('isSimpleBufferUpdate: false [eCropChanged changed]', 'changed_eCropChanged'),
                         ('shouldLatchUnsignaled: false (numStates=3)', 'multiple_states'),
                         ('shouldLatchUnsignaled: false (LatchUnsignaledConfig::Disabled)', 'disabled'),
                         ('shouldLatchUnsignaled: false (LatchUnsignaledConfig::AutoSingleLayer; isVsyncConfigEarly)', 'early_mode')]:
            self.assertEqual(reason(msg), tag)
        result = trial('BframeIsEarly vsyncId: 11 expectedPresentTime: 345')
        self.assertEqual(result['markers'], {'global_early_frame':1})

    def test_backpressure_conservative(self):
        log, timeline, trace = sample()
        extra = f'B|10|hasPendingBuffer {LAYER}'
        trace = trace.replace('B|10|latchBuffers',extra,1)
        result = analyze(trace,log,timeline,True)
        self.assertEqual(result['backpressure_and_target_latch'], 1)
        self.assertEqual(result['pressured_successor'], {'displayed':1,'swap_after_commit':1})

    def test_no_fence_decisions(self):
        result = trial()
        self.assertEqual(result['target_candidate_commits'], 0)
        self.assertEqual(result['target_rejections'], {})
        self.assertEqual(result['gaps'][0]['last_intervening'], {})

    def test_stream_mismatch(self):
        log, timeline, trace = sample()
        with self.assertRaises(ValueError):
            analyze(trace,log,timeline.replace(LAYER, LAYER+'0'),True)
        with self.assertRaises(ValueError):
            analyze(trace,log,timeline,False)


if __name__ == '__main__':
    unittest.main()
