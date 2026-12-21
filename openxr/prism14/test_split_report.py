# SPDX-License-Identifier: GPL-3.0-only
import unittest
from split_report import measure

LOG = """Prism eye=1280x1440
Prism XR_SPLIT mode=yield proc=1 result=0
Prism XR_SPLIT frame=72 handoff=71 skip=1 err=0 mean_us=23 max_us=34
PacificXR XR_SPACING last=1 first=200 publish=18000000 now=19000000 slot=22000000
"""


class SplitReport(unittest.TestCase):
    def test_only_latest_launch(self):
        result = measure(LOG+LOG)
        self.assertEqual((result['submissions'],result['grants'],result['kept_slots_in_log']),(72,71,1))

    def test_reject_broken_sequences(self):
        for old,new in [('frame=72','frame=144'),('skip=1','skip=0'),('proc=1','proc=0'),
                        ('err=0','err=1'),('slot=22000000','slot=21999999'),
                        ('first=200','first=0'),('mode=yield','mode=control')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                measure(LOG.replace(old,new))


if __name__=='__main__':
    unittest.main()
