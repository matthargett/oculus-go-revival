# SPDX-License-Identifier: GPL-2.0-only
import unittest
from analyze import records
key='PrismHome INPUT_KEY 1 22 -1 1025 0 0 1 183 184000000 184\n'
draw='PrismHome INPUT_DRAW 1 12 1 184100000 201300000 203400000 204100000 2560 1440\n'
post='PrismHome INPUT_POST 1 12 0 204110000 210000000 223000000 224000000 224000000 234000000\n'
lat='LAYER=SurfaceView[org.gorevival.xr14.home/org.gorevival.xr14.home.Home](BLAST)#119\nSF_BEGIN\n13888888\n204110000 234000000 210000000\n'
class Frames(unittest.TestCase):
    def test_join(self):
        row,=records(key+draw+post)
        self.assertEqual(row['status'],'producer')
        self.assertEqual(row['present']-row['event'],51000000)
    def test_wrong_id(self):
        row,=records(key+draw+post.replace('1 12','1 13'))
        self.assertNotIn('present',row)
    def test_pending(self):
        row,=records(key+draw+post.replace('234000000','-2'))
        self.assertNotIn('present',row)
    def test_infer_unique(self):
        row,=records(key+draw,lat+'SF_END')
        self.assertEqual(row['status'],'BLAST-inferred')
    def test_later_key_does_not_erase_join(self):
        second=key.replace('1 22','2 21').replace('183 184000000 184','310 311000000 311')
        first,other=records(key+draw+second,lat+'SF_END')
        self.assertEqual(first['status'],'BLAST-inferred')
        self.assertEqual(other['status'],'undrawn')
    def test_reject_ambiguous(self):
        row,=records(key+draw,lat+'204110000 240000000 210000000\nSF_END')
        self.assertNotIn('present',row)
    def test_reject_bad_layer(self):
        row,=records(key+draw,lat.replace('home','dawn')+'SF_END')
        self.assertNotIn('present',row)
    def test_missing_render(self):
        row,=records(key+post)
        self.assertEqual(row['status'],'undrawn')
    def test_future_event(self):
        row,=records(key.replace('183','185')+draw+post)
        self.assertEqual(row['status'],'clock/check')
if __name__=='__main__':unittest.main()
