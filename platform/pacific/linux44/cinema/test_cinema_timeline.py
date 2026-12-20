# SPDX-License-Identifier: GPL-2.0-only
import unittest
from cinema_timeline import join, intervals, PANEL_NS

def fixture():
    layer = 'SurfaceView[org.gorevival.cinema14/org.gorevival.cinema14.Cinema](BLAST)#3'
    origin = 12000000123
    log = [f'PacificCinema movie first open_ns={origin} input_us=1']
    rows = []
    for i in range(180):
        pts = i*1000000//30
        d = pts+100000
        log.append(f'PacificCinema movie sample frame={i} pts_us={pts} output_us={d-20000} '
                   f'release_us={d-14000} target_us={d} returned_us={d-13000} '
                   f'rendered_us={d} callback_us={d-11000}')
        desired = origin+d*1000+999
        p = origin+100000000+round(pts*1000/PANEL_NS)*PANEL_NS
        rows.append(f'{desired} {p} {desired}')
    log.append('PacificCinema CODEC_COMPLETE direct audio_steady_and_queued=true exact_callbacks=true')
    def block(values):
        return '\n'.join(['SF_BEGIN','13888888',*values,'SF_END'])
    return '\n'.join(log), '\n'.join(['LAYER='+layer,block(rows[:96]),block(rows[78:])]), rows

class Timeline(unittest.TestCase):
    def test_overlap(self):
        log,t,_ = fixture()
        result,frames=join(log,t)
        self.assertEqual(result['matched'],180)
        self.assertEqual(result['unseen_inside'],0)
        self.assertLess(frames[0]['present_minus_target_ns'],0)
        self.assertEqual(result['long_intervals_ending_at'],[])
    def test_observation_hole(self):
        log,t,r=fixture()
        result,_=join(log,t.replace(r[0]+'\n','').replace(r[80]+'\n',''))
        self.assertEqual((result['first'],result['unseen_inside']),(1,1))
        self.assertEqual(result['long_intervals_ending_at'],[81])
    def test_conflicts(self):
        log,t,r=fixture()
        with self.assertRaises(ValueError):join(log,t.replace(r[80],r[80][:-1]+'0',1))
        with self.assertRaises(ValueError):join(log,t.replace('BLAST','Other'))
        with self.assertRaises(ValueError):join(log.replace('frame=1 ','frame=2 '),t)
        with self.assertRaises(ValueError):join(log,t.replace(r[0],r[0].replace(r[0].split()[0],'1')))
        with self.assertRaises(ValueError):join(log,t.replace('SF_END','',1))
    def test_shared_present(self):
        log,t,r=fixture()
        t=t.replace(r[10].split()[1],r[9].split()[1])
        with self.assertRaises(ValueError):join(log,t)
        a,rows=intervals(t)
        self.assertEqual((a['distinct_presents'],a['shared_presents']),(179,1))
        self.assertIsNone(rows[9]['desired_ns'])
        self.assertEqual(a['gaps_gt50ms'],1)
    def test_disjoint(self):
        log,t,r=fixture()
        for row in r[78:96]:
            t=t.replace(row+'\n','',1)
        with self.assertRaises(ValueError):join(log,t)

if __name__=='__main__': unittest.main()
