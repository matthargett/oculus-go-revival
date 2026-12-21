# SPDX-License-Identifier: GPL-3.0-only
import unittest

from check_srgb import check, encode


def fixture():
    lines=['PacificXR XR_GL_FORMAT requested=0x8c43 storage=0x8c43']*2
    lines.append('PacificXR XR_GL_WINDOW encoding=0x2601')
    for eye in range(2):
        lines.append(f'PacificXR XR_GL_COLOR eye={eye} encoding=0x8c40 '
                     'source=119,151,151,255 window=119,151,151,255')
    return '\n'.join(lines)


class SrgbTest(unittest.TestCase):
    def test_expected(self):
        self.assertEqual(list(map(encode,(0,47,79,255))),[0,119,151,255])
        self.assertIn('PASS',check(fixture()))

    def test_wrong_transfer(self):
        for before,after in [('119,151,151','47,79,79'),('window=119','window=182'),
                             ('storage=0x8c43','storage=0x8058'),('eye=1','eye=0'),
                             ('encoding=0x8c40','encoding=0x2601')]:
            with self.subTest(after=after),self.assertRaises(ValueError):
                check(fixture().replace(before,after,1))
        with self.assertRaises(ValueError):
            check(fixture(),b'')


if __name__=='__main__':
    unittest.main()
