# SPDX-License-Identifier: GPL-2.0-only
import unittest
from cinema_stages import correlate
from test_cinema_timeline import fixture


def synthetic(gpu=True):
    log, text, raw = fixture()
    layer = text.split("LAYER=")[1].splitlines()[0]
    lines = []
    def emit(t, event, thread='surfaceflinger-11'):
        lines.append(f'{thread} [001] ...1 {t//1000000000}.{t%1000000000:09d}: {event}')
    for i, entry in enumerate(raw[:2], 1):
        d, p, _ = map(int, entry.split())
        emit(d-10000000, 'tracing_mark_write: I|11|presentIn 10.000 ms')
        emit(d-9500000, 'tracing_mark_write: I|11|latchBuffer '+layer+' - '+str(i))
        if gpu:
            cmd = 'ctx=2 ctx_prio=4 ts='+str(i)+' flags=CTX_SWITCH'
            emit(d-8000000, 'adreno_cmdbatch_queued: '+cmd, 'RenderEngine-12')
            emit(d-7000000, 'adreno_cmdbatch_retired: '+cmd, 'kgsl_worker-13')
        emit(p+10000, 'mdp_commit: num=0 play_cnt='+str(i), 'mdss_fb0-14')
    return log, text, '# entries-in-buffer/entries-written: {0}/{0}\n'.format(len(lines))+'\n'.join(lines)


class StageTests(unittest.TestCase):
    def test_components(self):
        report, rows = correlate(*synthetic())
        self.assertEqual(report['matched_latches'], 2)
        self.assertEqual(report['adjacent_latch_pairs'], 1)
        self.assertEqual(report['matched_gpu_commands'], 2)
        self.assertEqual(rows[0]["submit_to_retire_ns"], 1000000)
        for row in rows[:2]:
            self.assertEqual(row["present_minus_latch_ns"], row["latch_to_submit_ns"]+
                             row["submit_to_retire_ns"]+row["retire_to_present_ns"])
        b = rows[1]
        self.assertEqual(b["delay_change_ns"], b["change_latch_minus_target_ns"]+
                         b["change_present_minus_latch_ns"])

    def test_no_command(self):
        report, rows = correlate(*synthetic(False))
        self.assertEqual(report['matched_gpu_commands'], 0)
        self.assertEqual(report['matched_latches'], 2)
        self.assertNotIn("latch_to_submit_ns", rows[0])

    def test_wrong_context_and_missing_commit(self):
        log, text, trace = synthetic()
        report, _ = correlate(log, text, trace.replace("retired: ctx=2", "retired: ctx=3"))
        self.assertEqual(report['matched_gpu_commands'], 0)
        report, _ = correlate(log, text, trace.replace("num=0", "num=1", 1))
        self.assertEqual(report['matched_latches'], 1)
        self.assertEqual(report['adjacent_latch_pairs'], 0)

    def test_corrupt_or_unrelated(self):
        log, text, trace = synthetic()
        for bad in (trace.replace("10/10", "10/20"), trace.rsplit('\n', 1)[0],
                    trace.replace("BLAST", "Other"), trace.replace("10.000 ms", "20.000 ms")):
            with self.assertRaises(ValueError):
                correlate(log, text, bad)


if __name__ == '__main__':
    unittest.main()
