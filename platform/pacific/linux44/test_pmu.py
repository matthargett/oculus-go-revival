# SPDX-License-Identifier: GPL-2.0-only
from pmu_report import records, report, suspect_gpu
from pmu_slots import PERIOD, presentations, refreshes, summary
import unittest

TEXT = """PMU watch uid=0 seconds=2
PMU begin app=gles ns=3 uid=0 seconds=2 hz=100
PMU attach target=gles pid=12 tids=2 omitted=0
PMU missing target=sf
PMU timing start_ns=99 stop_ns=2000000101 first_ns=100 last_ns=2000000100
PMU gpu tick=1 ns=1000000100 ok=1 tp_l1_miss=10 tp_l1_req=100 gmem_read=1
PMU proc tick=1 target=gles minflt=2 majflt=0 ut=3 st=1
PMU gpu tick=2 ns=2000000100 ok=1 tp_l1_miss=5 tp_l1_req=200
PMU proc tick=2 target=gles minflt=1 majflt=1 ut=5 st=1
PMU task target=gles tid=12 comm=demo minflt=1 majflt=0 ut=3 st=0 cycles=500/5/10
PMU task target=gles tid=13 comm=warp stat_invalid=1 cycles=100/5/5
PMU end app=gles ns=2000000110
"""

class TestPMU(unittest.TestCase):
    def test_data(self):
        r1,r2 = map(report,records(TEXT*2))
        self.assertEqual(r1,r2)
        d = r1['targets']['gles']
        self.assertEqual((d['minflt'],d['majflt'],d['exited']),(3,1,1))
        self.assertEqual(d['cpu']['cycles'],dict(raw=600,scaled=1100,coverage=.666667,n=2))
        self.assertEqual(r1['warnings']['non_monotonic_or_missing'],['gmem_read'])
        self.assertNotIn('gmem_read',r1['gpu'])
        self.assertIsNone(r1['sp_ic_miss_pct'])
        self.assertEqual(r1['tp_miss_pct'],5.0)
        self.assertEqual(r1['gpu_rates_per_s']['tp_l1_req'],150.0)
    def test_lockstep(self):
        rows = [dict(fs_tex=1_000_000+i,sp_busy=1_000_003+i,
                     color_hit=200,color_blocks=10,tp_l1_req=2000,tp_l1_miss=1)
                for i in range(3)]
        totals = {k:sum(r[k] for r in rows) for k in rows[0]}
        warnings = {}
        flagged = suspect_gpu(totals,rows,warnings)
        self.assertEqual(set(flagged),{'fs_tex','sp_busy','color_hit','color_blocks'})
        self.assertEqual(totals,{'tp_l1_req':6000,'tp_l1_miss':3})
        self.assertEqual(set(warnings),{'gpu_order','gpu_lockstep'})
    def test_slots(self):
        trace = """LAYER=org.gorevival.xr14.dawn/org.gorevival.xr14.PrismSurface#5
SF_BEGIN
13888888
1 100 10
2 200 20
SF_END
SF_BEGIN
13888888
2 200 20
3 300 30
SF_END
"""
        self.assertEqual(presentations(trace,'dawn'),[100,200,300])
        for wrong in [trace.replace('dawn','gles'),trace[:-4],trace.replace('13888888','16666667'),
                      trace.replace('2 200 20','2 200 21',1),trace.replace('2 200 20','4 150 40',1)]:
            with self.assertRaises(ValueError):
                presentations(wrong,'dawn')
        shown=[PERIOD*i for i in [0,1,2,3,5,6]]
        start,end=0,PERIOD*6
        r=dict(app='gles',timing=dict(first_ns=start,last_ns=end),warnings={},
               faults=[dict(pid=3,ns=PERIOD*4-100)], targets=dict(gles={'pid':1},sf={'pid':3},hwc={'pid':4}))
        joined=summary(r,shown)
        self.assertEqual(joined['missed'],1)
        self.assertEqual(joined['windows'][0]['missed_with'],1)
        self.assertEqual(joined['windows'][0]['shown_with'],0)
        with self.assertRaises(ValueError):
            refreshes(shown[1:],start,end)
        r['warnings']['fault_stream']={'lost':1}
        with self.assertRaises(ValueError):
            summary(r,shown)
    def test_partial_cpu(self):
        raw = TEXT.replace('cycles=100/5/5','cycles=100/5/5 insns=500/5/5')
        r=report(next(records(raw)))
        self.assertNotIn('insns',r['targets']['gles']['cpu'])
        self.assertEqual(r['targets']['gles']['partial_cpu']['insns']['scaled'],500)
        self.assertEqual(r['warnings']['partial_events_gles']['insns'],[12])
    def test_partial(self):
        with self.assertRaises(ValueError):
            list(records(TEXT.split('PMU end')[0]))
        for a,b in [('cycles=500/5/10','cycles=500/12/10'), ('tids=2','tids=3'),
                    ('gpu tick=2','gpu tick=3'), ('end app=gles','end app=vulkan')]:
            with self.assertRaises(ValueError):
                list(map(report,records(TEXT.replace(a,b))))
    def test_faults(self):
        t=TEXT.replace('PMU end', """PMU streams requested=4 failed=0 errno=0
PMU rings records=4 lost=0 skipped=0 bad=0 throttle=0
PMU fault ns=500 pid=12 tid=12 cpu=0 major=0
PMU fault ns=300 pid=12 tid=12 cpu=1 major=0
PMU fault ns=900 pid=12 tid=13 cpu=1 major=0
PMU fault ns=1000 pid=12 tid=12 cpu=3 major=1
PMU end""")
        r=report(next(records(t)))
        self.assertEqual(r['faults'][0]['ns'],300)
        self.assertEqual(r['targets']['gles']['sampled_minor'],3)
        self.assertNotIn('fault_delta_gles',r['warnings'])
        r=report(next(records(t.replace('minflt=2','minflt=3').replace('lost=0','lost=98'))))
        self.assertIn('fault_delta_gles',r['warnings'])
        self.assertEqual(r['warnings']['fault_stream'],{'lost':98})
        for a,b in [('requested=4','requested=3'),('ns=500','ns=12'),('records=4','records=2'),
                    ('tid=13 cpu','tid=14 cpu'), ('major=1','major=2')]:
            with self.assertRaises(ValueError):
                report(next(records(t.replace(a,b))))
    def test_bad_read(self):
        r=report(next(records(TEXT.replace('ok=1','ok=0'))))
        self.assertIn('gpu_read',r['warnings'])
        self.assertNotIn('gpu',r)
        r=report(next(records(TEXT.replace('proc tick=1','proc tick=2'))))
        self.assertNotIn('majflt',r['targets']['gles'])

if __name__=='__main__':
    unittest.main()
