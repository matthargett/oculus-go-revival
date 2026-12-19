# SPDX-License-Identifier: GPL-3.0-only
import unittest
from timeline import summary

LAYER='org.gorevival.xr14.gles/org.gorevival.xr14.PrismSurface#22\n'
def window(*ticks):
    rows=''.join(f'{p-10} {p} {p-2}\n' for p in (i*13904000 for i in ticks))
    return 'SF_BEGIN\n13888888\n'+rows+'0 0 0\n991 9223372036854775807 1\nSF_END\n'

class Timeline(unittest.TestCase):
    def test_shared_ticks(self):
        r=summary(LAYER+window(1,2,4,5)+window(4,5,6))
        self.assertEqual((r['intervals'],r['missed'],r['coverage_pct']),(4,1,80.0))

    def test_one_dump(self):
        self.assertEqual(summary(LAYER+'13888888\n1 2 1\n3 13904002 4\n')['missed'],0)

    def test_reject_gaps_and_restarts(self):
        for b in (window(3,4),window(2,1,3).replace('13904000 ','13904001 '),
                  'SF_BEGIN\n',LAYER.replace('#22','#44'),window(2,3).replace('41712000 ','41712001 ').replace('41711990 ','27707990 ')):
            with self.assertRaises(ValueError):
                summary(LAYER+window(1,2)+b)

if __name__=='__main__':
    unittest.main()
