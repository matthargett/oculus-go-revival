# SPDX-License-Identifier: BSD-3-Clause
from io import BytesIO
import unittest

from stage_chrome import insert, SEPARATOR


HEADER = (b'first R 1710659644 644 0 0 4 0 0\n'
          b'system/app/CompanionDeviceManager D 1710659644 755 0 0\n'
          b'last R 1710659644 644 0 0 3 4 0\n#\n' + SEPARATOR)


class Stage(unittest.TestCase):
    def test_unchanged_neighbors(self):
        dst = BytesIO()
        insert(BytesIO(HEADER + b'1234xyz'), dst, BytesIO(b'APK'), 3)
        rows, data = dst.getvalue().split(SEPARATOR)
        self.assertIn(b'/ChromePublic.apk R 1710659644 644 0 0 3 4 0\n', rows)
        self.assertIn(b'last R 1710659644 644 0 0 3 7 0\n', rows)
        self.assertEqual(data, b'1234APKxyz')

    def test_malformed(self):
        for header, data in [(HEADER, b'short'), (HEADER, b'trailing'),
                             (HEADER.replace(b'3 4 0', b'3 5 0'), b'1234xyz'),
                             (HEADER.replace(b'Companion', b'Other'), b'1234xyz')]:
            with self.assertRaises(ValueError):
                insert(BytesIO(header + data), BytesIO(), BytesIO(b'APK'), 3)


if __name__ == '__main__':
    unittest.main()
