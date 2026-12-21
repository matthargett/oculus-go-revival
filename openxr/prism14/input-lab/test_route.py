# SPDX-License-Identifier: GPL-2.0-only
import unittest
from route import routed,last_launch,full_window
from test_scene_timing import pad,prior,history,sent
route='XR_INPUT_PATH 1 0 0 0 300 345 445 490 495\n'
class Route(unittest.TestCase):
    def test_full_window(self):
        rows=[dict(status='matched',sf_confirmed=1,serial=i+1,injected_serial=i+1,
                   mode=i//4%2,direct=i//4%2) for i in range(96)]
        self.assertTrue(full_window(rows))
        self.assertFalse(full_window(rows[:-1]))
        for change in [dict(injected_serial=1),dict(direct=0),dict(sf_confirmed=0)]:
            self.assertFalse(full_window(rows[:-1]+[dict(rows[-1],**change)]))
    def test_launch(self):
        marker='Prism eye=1280x1440 source=640x720\n'
        self.assertEqual(last_launch(history+marker+pad),marker+pad)
        for log in (history,marker+marker,pad+marker,route+marker):
            with self.assertRaises(ValueError):
                last_launch(log)
    def test_causal(self):
        r,=routed(pad+route+prior+history,sent,0)
        self.assertEqual((r['status'],r['first']),('matched',345))
    def test_stale_key(self):
        r,=routed(pad+route.replace('300','290')+prior+history,sent,0)
        self.assertEqual(r['status'],'dispatch-order')
    def test_cursor_order(self):
        r,=routed(pad+route.replace('495','489')+prior+history,sent,0)
        self.assertEqual(r['status'],'pose-order')
    def test_disagreeing_policy(self):
        r,=routed(pad+route.replace('1 0 0','1 1 0')+prior+history,sent,0)
        self.assertEqual(r['status'],'dispatch-order')
if __name__=='__main__':unittest.main()
