#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Local parser tests with synthetic component names only."""
import runpy
import unittest
import sys
from parse import parse
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
avcs = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'test.py'))
entries = ['entry'+str(n) for n in range(90)]
payload = '|'.join(entries)+'|'
messages = []
for kind in ('dais','codecs','platforms'):
    messages.append(f'asoc {kind} count={len(entries)} bytes={len(payload)}')
    for off in range(0,len(payload),300):
        messages.append(f'asoc {kind} offset={off} names={payload[off:off+300]}')
messages.append('asoc inventory rc=0')
block = '\n'.join(messages)
console = avcs['log'](avcs['EXAMPLE'].replace('adsp AVCS rc=0', block + '\nadsp AVCS rc=0'))


class TestInventory(unittest.TestCase):
    def test_complete(self):
        self.assertEqual(parse(console)['dais'], entries)

    def test_four_pages(self):
        def make_dais(count):
            data = "Example|" * count
            header = f"asoc dais count={count} bytes={len(data)}"
            body = [f"asoc dais offset={i} names={data[i:i+300]}"
                    for i in range(0, len(data), 300)]
            return avcs['log'](avcs['EXAMPLE'].replace(
                'adsp AVCS rc=0', '\n'.join([header, *body]) + '\n' +
                block[block.index("asoc codecs "):] + '\nadsp AVCS rc=0'))
        self.assertEqual(len(parse(make_dais(700))['dais']), 700)
        with self.assertRaises(ValueError):
            parse(make_dais(2048))

    def test_order(self):
        with self.assertRaises(ValueError):
            parse(avcs['log'](avcs['EXAMPLE'] + '\n' + block))

    def test_missing(self):
        for src,dst in [('offset=300','offset=600'),('count=90','count=91'),
                        ('inventory rc=0','inventory rc=-5'),('entry0|','entry|')]:
            with self.assertRaises(ValueError):
                parse(console.replace(src,dst))


if __name__ == '__main__':
    unittest.main()
