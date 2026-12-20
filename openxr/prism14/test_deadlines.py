# SPDX-License-Identifier: GPL-3.0-only
import unittest
from deadlines import SCAN, report, trace_data, gpu_stats, stream_info, scheduled, stage_by_estimated_slot
from history import Frame

LAYER = 'org.gorevival.xr14.vulkan/test.PrismSurface#1'


def event(stamp, details, kind='tracing_mark_write', thread='surfaceflinger-33'):
    return f' {thread}  [001] ...1 {stamp//10**9}.{stamp%10**9:09d}: {kind}: {details}'


def capture(spare=True, pending=False):
    trace = ['# entries-in-buffer/entries-written: 4/4']
    log, timeline = [], ['LAYER=' + LAYER, 'SF_BEGIN']
    for i in (10,11,13):
        p = i*SCAN
        ready = p - SCAN - (300000 if pending else 2*SCAN)
        f = Frame(i, i//2, p-5*SCAN, p-4*SCAN, p-4*SCAN+1, p-3*SCAN, p-SCAN, SCAN,
                  0,p-3*SCAN,ready,p-SCAN,p-SCAN+10,p-SCAN+10,-1,p,-2,-2)
        if i == 13:
            # The intervening unlatched post is retained in the history.
            missing = f._replace(id=12, ready=ready-10, present=-1, latch=-1)
            log.append('PacificXR XR_HISTORY row '+' '.join(map(str,missing)))
            if spare:
                trace.append(event(p-2*SCAN-100000, 'B|33|commit 12'))
        log.append('PacificXR XR_HISTORY row '+' '.join(map(str,f)))
        timeline.append(f'{f.request} {p} {f.ready}')
        trace.append(event(f.latch-100000, f'B|33|commit {i}'))
        trace.append(event(f.latch+10000, f'I|33|latchBuffer {LAYER} - {i}'))
    return '\n'.join(log), '\n'.join(timeline+['SF_END']), '\n'.join(trace)


class TestDeadlines(unittest.TestCase):
    def test_commit(self):
        report1 = report(*capture())
        self.assertEqual(report1['superseded_posts'],1)
        self.assertEqual(report1['trace']['counts']['posted_ready_before_commit'],1)
        self.assertEqual(report1['trace']['marker_latches'],3)

    def test_pending(self):
        self.assertEqual(report(*capture(pending=True))['trace']['counts']['acquire_pending_at_commit'],1)

    def test_long(self):
        self.assertEqual(report(*capture(spare=False))['trace']['counts']['long_commit_interval'],1)

    def test_wrong_window(self):
        log, timeline, trace = capture()
        with self.assertRaises(ValueError):
            report(log,timeline,trace.replace('#1 -', '#2 -'))

    def test_trace_loss(self):
        for text in ('', 'entries-in-buffer/entries-written: 4/9', 'entries-in-buffer/entries-written: 5/5\nLOST 3 EVENTS'):
            with self.assertRaises(ValueError):
                trace_data(text,LAYER)

    def test_active_ticks(self):
        frames = [Frame(1,1,0,0,100,500,0,0,0,0,3000200,0,0,0,0,0,0,0)]
        b={(4,9):dict(task='PrismWarp',queued=150,submitted=190,retired=3000200,ticks=100,start=19300,retire=57700)}
        stats=gpu_stats(b,frames,19200000)
        self.assertEqual(stats['ms']['warp_wait_active'],[1,1,1])
        self.assertEqual(stats['ms']['warp_active'],[2,2,2])
        self.assertEqual(gpu_stats(b,frames,100)['counts']['clock_mismatch'],1)


    def test_streamed(self):
        log, timeline, trace = capture()
        raw = trace.split('\n',1)[1]
        size = len(raw.encode())
        info = f'finished trace=2 bytes={size} truncated=0 tail=0\n'
        for cpu in range(4):
            info += f'trace=2 cpu={cpu} entries: 0\noverrun: 0\ncommit overrun: 0\ndropped events: 0\n'
        self.assertTrue(stream_info(info, 2, size))
        self.assertEqual(report(log, timeline, raw, streamed=True)['trace']['commits'],4)
        for broken in (info.replace('overrun: 0','overrun: 1'),
                       info.replace('cpu=1','cpu=2'),info.replace('finished','capped'),
                       info.replace('truncated=0','truncated=1'),info.replace('tail=0','tail=2')):
            with self.assertRaises(ValueError):
                stream_info(broken, 2, size)
        with self.assertRaises(ValueError):
            stream_info(info, 2, size+1)

    def test_scheduler(self):
        events = [(0,'I'),(100,'B'),(130,'W'),(145,'I'),(170,'R'),(240,'I'),(270,'B')]
        self.assertEqual(scheduled(events, 20, 250), dict(scheduled=115, runnable=85, asleep=30, unknown=0))
        self.assertEqual(scheduled(events, 260, 360)['unknown'],90)
        self.assertEqual(scheduled([(0,'B'),(10,'I')],0,10)['unknown'],10)
        self.assertIsNone(scheduled([],0,5))

    def test_scheduler_lines(self):
        text = 'SF 1.000300 I\nSF 1.003456 R'
        *_, stages, batches = trace_data(text, LAYER, True)
        self.assertEqual(stages['schedule'], [(1000300000,'I'),(1003456000,'R')])
        with self.assertRaises(ValueError):
            trace_data('SF 1.000 X', LAYER, True)

    def test_delayed_layer_marker(self):
        log, timeline, trace = capture()
        # SF enters latchBuffers, then dispatches the exact layer much later.
        entry = 9*SCAN
        old = event(entry+10000, f'I|33|latchBuffer {LAYER} - 10')
        trace = trace.replace(old, event(entry-3000, 'B|33|latchBuffers')+'\n'+
                              event(entry+5800000, f'I|33|latchBuffer {LAYER} - 10'))
        self.assertEqual(report(log, timeline, trace)['trace']['marker_latches'],3)

    def test_stage(self):
        s = dict(commit=30, latch=40, HwcPresentOrValidateDisplay=60, presentAndGetReleaseFences=90)
        self.assertEqual(stage_by_estimated_slot(s, 50, []), 'HwcPresentOrValidateDisplay')
        self.assertEqual(stage_by_estimated_slot(s, 50, [20]), 'intervening_commit')
        self.assertEqual(stage_by_estimated_slot(s, 95, []), 'after_present_call')
        self.assertEqual(stage_by_estimated_slot({}, 1, []), 'unobserved')

    def test_latch_clock(self):
        log, timeline, trace = capture()
        trace = trace.replace('0.', '2.')
        with self.assertRaises(ValueError):
            report(log, timeline, trace)

    def test_elided_task_name(self):
        def queued(tid, name, ctx, ts):
            return event(ts*1000, f'ctx={ctx} ctx_prio=8 ts={ts} queued=1',
                         'adreno_cmdbatch_queued', f'{name}-{tid}')
        trace = '\n'.join((queued(44,'PrismWarp',5,1),queued(44,'<...>',5,2),
                           queued(45,'<...>',5,3),queued(44,'<...>',6,4)))
        *_,batches = trace_data(trace,LAYER,True)
        self.assertEqual(batches[5,2]['task'],'PrismWarp')
        self.assertTrue(batches[5,2]['inferred'])
        self.assertEqual(batches[5,3]['task'],'<...>')
        self.assertEqual(batches[6,4]['task'],'<...>')
        *_,conflict = trace_data(trace+'\n'+queued(44,'Other',5,5),LAYER,True)
        self.assertEqual(conflict[5,2]['task'],'<...>')

    def test_elided_latch(self):
        log,timeline,trace = capture()
        head,last = trace.rsplit('\n',1)
        trace = head+'\n'+last.replace('surfaceflinger-','<...>-')
        self.assertEqual(report(log,timeline,trace)['trace']['marker_latches'],3)

    def test_shared_nonwarp(self):
        warp = dict(task='PrismWarp',queued=150,submitted=190,retired=3000200,
                    ticks=100,start=19300,retire=57700)
        batches = {(4,10):warp, (4,11):dict(warp,task='producer'),
                   (5,20):dict(warp,task='outside',retire=38500)}
        stats = gpu_stats(batches, [], 19200000)
        self.assertEqual(stats['counts']['shared_nonwarp_batches'],1)
        self.assertEqual(stats['ms']['shared_nonwarp_active'],[2,2,2])
        self.assertEqual(stats['ms']['other_active'],[1.5,2,2])

    def test_queue_order(self):
        frame = Frame(1,1,0,0,100,500,0,0,0,0,14000000,0,0,0,0,0,0,0)
        warp = dict(task='PrismWarp',queued=150,submitted=190,retired=14000000,
                    ticks=100,start=19300,retire=57700)
        other = dict(task='app',queued=10)
        stats = gpu_stats({(4,10):warp, (5,9):other}, [frame], 19200000)
        self.assertEqual(stats['same_context_queue_order'],{})
        stats = gpu_stats({(4,10):warp, (4,9):other}, [frame], 19200000)
        self.assertEqual(stats['same_context_queue_order'],
                         {'over_13ms':1,'over_13ms_within_4ms':1})

    def test_preempted_inside_latch_buffers(self):
        log, timeline, trace = capture()
        latch = 9*SCAN
        trace = trace.replace(event(latch-100000, 'B|33|commit 10'),
                              event(latch-4600000, 'B|33|commit 10')+'\n'+
                              event(latch-4000000, 'B|33|latchBuffers'))
        self.assertEqual(report(log, timeline, trace)['trace']['marker_latches'],3)
        trace = trace.replace(event(latch-4000000, 'B|33|latchBuffers'),
                              event(latch+200000, 'B|33|latchBuffers'))
        trace = trace.replace(event(latch+10000, f'I|33|latchBuffer {LAYER} - 10'),
                              event(latch+350000, f'I|33|latchBuffer {LAYER} - 10'))
        with self.assertRaises(ValueError):
            report(log, timeline, trace)

    def test_duplicate_marker(self):
        log, timeline, trace = capture()
        with self.assertRaises(ValueError):
            report(log, timeline, trace+'\n'+trace.splitlines()[-1])


if __name__=='__main__':
    unittest.main()
