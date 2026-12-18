# SPDX-License-Identifier: GPL-2.0-only
import unittest
from result import result

class Check(unittest.TestCase):
    def test_identity_size_and_posts(self):
        log = ('ActivityManager Start proc 99:org.gorevival.xr14.dawn/u0a10\n'
               'XR_RGB Vulkan PASS window=1440x2560 eyes=1280x1440x2 released=12345678/99999999 '
               'presentedBuffer=12345678/99999999 mismatch=0/0 total=3686400\n'
               'SF post Vulkan frame=1\nSF post Vulkan frame=4\n')
        self.assertEqual(result(log, 'dawn')['lastPost'],4)
        for old,new in [('1440x2560','720x1280'),('1280x1440','960x1080'),('0/0','1/0'),
                        ('99999999','12345678'),('presentedBuffer=1','presentedBuffer=2'),
                        ('frame=4','frame=3'),('frame=1','frame=3'),('PASS','FAIL')]:
            with self.assertRaises(ValueError):
                result(log.replace(old,new),'dawn')
        for bad in [log + log,log + 'FATAL EXCEPTION', '']:
            with self.assertRaises(ValueError):
                result(bad,'dawn')
        with self.assertRaises(ValueError):
            result(log,'vulkan')

if __name__ == '__main__':
    unittest.main()
