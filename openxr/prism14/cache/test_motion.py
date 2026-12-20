# SPDX-License-Identifier: GPL-3.0-only
"""Check native rotation, frozen single views and invalid capture headers."""
import struct
import unittest

from motion import W, H, LENGTH, check, changes, centers


def capture(portrait, eyes):
    width, height = (H, 2*W) if portrait else (2*W, H)
    f=bytearray(LENGTH)
    struct.pack_into('<4I',f,0,width,height,1,1)
    for eye in eyes:
        for y in range(H//2,H//2+80):
            for x in range(eye*W+W//2,eye*W+W//2+64):
                i=x*H+H-1-y if portrait else y*width+x
                f[16+4*i+1]=90
    return f


class Motion(unittest.TestCase):
    def test_rotated(self):
        self.assertEqual(centers(capture(True,[0,1])),centers(capture(False,[0,1])))
        counts=changes(capture(True,[]),capture(False,[0,1]))
        self.assertEqual(counts,[5120,5120])
        check(counts)

    def test_stale(self):
        for eyes in ([],[0],[1]):
            with self.assertRaisesRegex(ValueError,'stale eye'):
                check(changes(capture(False,[]),capture(True,eyes)))
        with self.assertRaisesRegex(ValueError,'asymmetric'):
            check([3000,12500])

    def test_bad_inputs(self):
        for data in (b'',bytes(LENGTH),bytes(LENGTH+1)):
            with self.assertRaises(ValueError):
                centers(data)


if __name__=='__main__':
    unittest.main()
