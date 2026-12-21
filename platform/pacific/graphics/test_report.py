# SPDX-License-Identifier: Apache-2.0
import base64
import gzip
import json
import unittest
from report import extract


def parts(stage, value):
    data = base64.b64encode(gzip.compress(json.dumps(value).encode())).decode()
    return [f'GoCapabilities CAPDATA {stage} 0 2 {data[:20]} ',
            f'I GoCapabilities: CAPDATA {stage} 1 2 {data[20:]}']


def fixture():
    return ['other tag device state', 'GoCapabilities CAPBEGIN 1',
            *parts(0, {'hasWindow': True, 'devices': []}),
            *parts(1, {'hasWindow': True, 'extensions': 'b a ', 'gles': {'extensions': 'a b'}}),
            'GoCapabilities CAPFRONT start', 'GoCapabilities CAPFRONT end',
            *parts(2, {'hasWindow': True}), 'GoCapabilities CAPDONE 1']


class ReportTest(unittest.TestCase):
    def test_valid(self):
        report = extract(fixture())
        self.assertEqual(report['vulkan'], dict(hasWindow=True, devices=[]))
        self.assertEqual(report['egl']['extensions'], ['a', 'b'])
        self.assertEqual(report['egl']['gles']['extensions'], ['a', 'b'])
        self.assertEqual(set(report), {'schema', 'egl', 'vulkan', 'front'})

    def test_missing_or_interleaved(self):
        for index in [1, 2, 3, 4, 5, 8, 9, 10]:
            a = fixture()
            a.pop(index)
            with self.assertRaises(ValueError):
                extract(a)
        with self.assertRaises(ValueError):
            extract(fixture() * 2)

    def test_wrong_counts(self):
        a = fixture()
        a[2] = a[2].replace('0 0 2 ', '0 0 3 ')
        with self.assertRaises(ValueError):
            extract(a)

    def test_bad_data(self):
        a = fixture()
        a[2] = a[2][:-3] + '!?'
        with self.assertRaises(ValueError):
            extract(a)


if __name__ == '__main__':
    unittest.main()
