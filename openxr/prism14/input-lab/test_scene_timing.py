# SPDX-License-Identifier: GPL-2.0-only
from unittest import TestCase,main
from scene_timing import rows
pad='Prism XR_PAD 1 204 22 8 1025 0 0 300 400 500 700 1600\n'
sent='PRISM_UINPUT 0 1 106 289 309 1\n'
history='PacificXR XR_HISTORY row 472 204 601 505 630 651 720 167 0 640 740 850 940 940 -1 1200 979 1199\n'
later=history.replace('472','473').replace('1200','1500')
prior=history.replace('472 204','471 203')
class TestJoin(TestCase):
    def test_first(self):
        r,=rows(pad+prior+later+history,sent,0)
        self.assertEqual((r['frame'],r['present'],r['status']),(472,1200,'matched'))
    def test_missing(self):
        r,=rows(pad+prior+history.replace('204','205'),sent,0)
        self.assertEqual(r['status'],'pair-unseen')
    def test_different_epoch(self):
        r,=rows(pad+prior+history.replace('601','499'),sent,0)
        self.assertEqual(r['status'],'publication-outside-API')
    def test_missing_predecessor(self):
        r,=rows(pad+history,sent,0)
        self.assertEqual(r['status'],'source-transition-unknown')
    def test_rotated(self):
        r,=rows(pad.replace('204 22','204 19')+prior+history,sent,0)
        self.assertEqual(r['status'],'matched')
    def test_secondary_check(self):
        t='LAYER=org.gorevival.xr14.vulkan/org.gorevival.xr14.PrismSurface#12\nSF_BEGIN\n410 1200 740\nSF_END\n'
        r,=rows(pad+prior+history,t+sent,0)
        self.assertEqual((r['status'],r['sf_confirmed']),('matched',1))
        r,=rows(pad+prior+history,t.replace('740','741')+sent,0)
        self.assertEqual(r['status'],'no-sf-corroboration')
    def test_pending(self):
        r,=rows(pad+prior+history.replace('1200','-2')+later,sent,0)
        self.assertEqual(r['status'],'bad-first-fence')
    def test_wrong_channel(self):
        r,=rows(pad+prior+history,sent.replace('106','105'),0)
        self.assertEqual(r['status'],'injection-unverified')
    def test_no_early_substitute(self):
        r,=rows(pad+prior+history+later,'',0)
        self.assertEqual((r['pair'],r['present']),(204,1200))
if __name__=='__main__':main()
