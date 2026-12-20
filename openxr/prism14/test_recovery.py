# SPDX-License-Identifier: GPL-3.0-only
import unittest
from history import Frame, SCAN
from recovery import check_recovery


def capture(extra=0, pair=8):
    log = []
    timeline = ['LAYER=org.gorevival.xr14.vulkan/test.PrismSurface#1', 'SF_BEGIN']
    for i in range(10,18):
        start = (i+(i==17))*SCAN
        p = (i+3)*SCAN+3000000+(extra if i==17 else 0)
        ready = start+5000000
        row = Frame(i, i//2+(i==17), start-1, start, start+1, start+2000000,
                    start+SCAN, SCAN, 0, start+1000000, ready, p-SCAN, -1, -1, -1, p, -1, -1)
        log.append('PacificXR XR_HISTORY row '+' '.join(map(str, row)))
        if i==10:
            log.append(f'PacificXR XR_RECOVER pair={pair}')
        timeline.append(f'{row.request} {p} {ready}')
    return '\n'.join(log), '\n'.join(timeline+['SF_END'])


class TestRecovery(unittest.TestCase):
    def test_one_scan(self):
        out = check_recovery(*capture())
        self.assertEqual(out['counts'], {'recovered':1,'verified_recovered':1})
        self.assertEqual(out['events'][0]['post'],16)

    def test_recent_guard(self):
        log, timeline = capture()
        event = check_recovery(log, timeline)['events'][0]
        self.assertFalse(event['recent_latched_by_swap'])
        self.assertEqual(event['recent_latch_before_swap_ms'],-1.0)
        rows = log.splitlines()
        words = rows[5].split()
        self.assertEqual(words[3],'14')
        words[14] = str(16*SCAN)
        rows[5] = ' '.join(words)
        event = check_recovery('\n'.join(rows), timeline)['events'][0]
        self.assertTrue(event['recent_latched_by_swap'])
        self.assertEqual(event['recent_latch_before_swap_ms'],2.0)

    def test_missed(self):
        out = check_recovery(*capture(extra=SCAN))
        self.assertEqual(out['counts']['verified_missing_scan'],1)
        self.assertEqual(out['followup']['groups']['immediate']['missing_slots'],1)
        self.assertEqual(out['followup']['truncated'],1)

    def test_subsequent_windows(self):
        log, timeline = capture()
        rows = timeline.splitlines()[:-1]
        p = int(rows[-1].split()[1])
        for offset in range(1,34):
            p += SCAN*(2 if offset in (8,9,33) else 1)
            rows.append(f'1 {p} 1')
        out = check_recovery(log, '\n'.join(rows+['SF_END']))
        self.assertEqual(out['followup']['truncated'],0)
        self.assertEqual(out['followup']['layer_anchors'],1)
        groups = out['followup']['groups']
        self.assertEqual(groups['immediate']['missing_slots'],0)
        self.assertEqual(groups['following_1_to_8'],dict(intervals=8,missing_slots=1))
        self.assertEqual(groups['following_9_to_32'],dict(intervals=24,missing_slots=1))
        self.assertEqual(groups['outside']['missing_slots'],1)
        self.assertEqual([r['offset'] for r in out['events'][0]['layer_losses']],[8,9])

    def test_conflict(self):
        log, timeline = capture()
        rows = timeline.splitlines()
        rows[-2] = rows[-2].rsplit(' ',1)[0]+' 1'
        out = check_recovery(log, '\n'.join(rows))
        self.assertEqual(out['counts'],{'layer_conflict':1})

    def test_outside_layer(self):
        log, timeline = capture()
        rows = timeline.splitlines()
        out = check_recovery(log, '\n'.join(rows[:-2]+rows[-1:]))
        self.assertEqual(out['counts'],{'recovered':1})

    def test_unreported_tail(self):
        log, timeline = capture()
        out = check_recovery(log.rsplit('\n',1)[0], timeline)
        self.assertEqual(out['counts'],{'incomplete_tail':1})

    def test_report_unrelated_gap(self):
        log, timeline = capture()
        previous = log.splitlines()[0].replace('row 10 ', 'row 8 ')
        result = check_recovery(previous+'\n'+log, timeline)
        self.assertEqual(result['history_holes'],[dict(after=8,before=10)])
        self.assertEqual(result['counts']['verified_recovered'],1)

    def test_reject_missing_in_window(self):
        log, timeline = capture()
        lines = log.splitlines()
        del lines[4]
        with self.assertRaisesRegex(ValueError,'missing post IDs'):
            check_recovery('\n'.join(lines), timeline)

    def test_wrong_pair(self):
        with self.assertRaises(ValueError):
            check_recovery(*capture(pair=9))


class TestLive(unittest.TestCase):
    check = ('PacificXR XR_DRAIN_CHECK pair=8 rc=0 acquire=1 latch=-2 first=-2 '
             'dequeue=-2 elapsed_us=121 allow=1')
    recover = 'PacificXR XR_RECOVER pair=8'

    def run_check(self, lines):
        log, timeline = capture()
        return check_recovery(log.replace(self.recover, '\n'.join(lines)), timeline)

    def test_approval(self):
        self.assertEqual(self.run_check([self.check, self.recover])['live']['checked'], 1)
        self.assertEqual(self.run_check([self.recover])['live']['checked'], 0)

    def test_veto(self):
        veto = self.check.replace('allow=1', 'allow=0').replace('latch=-2', 'latch=1')
        self.assertEqual(self.run_check([veto])['live']['vetoed'], 1)
        with self.assertRaises(ValueError):
            self.run_check([veto, self.recover])

    def test_missing_or_bad_check(self):
        for lines in ([self.check], [self.check, self.check, self.recover],
                      [self.check.replace('latch=-2', 'latch=-1'), self.recover],
                      [self.check.replace('121', '4100'), self.recover],
                      [self.check[:-1], self.recover]):
            with self.assertRaises(ValueError):
                self.run_check(lines)
