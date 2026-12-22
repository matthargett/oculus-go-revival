# SPDX-License-Identifier: Apache-2.0
import unittest
from report import layer, probe


def history(rows):
    return 'LAYER=SurfaceView[org.gorevival.xr14.shared/.Probe](BLAST)#77\nSF_BEGIN\n13888888\n'+rows+'SF_END\n'


def launch(mode='continuous', copy=1, ok=True):
    rows = [f'start mode={mode}', 'width=1440 height=2434 usage=159', f'count=1 readback={copy}', 'acquired']
    for n in [24, 48, 72]:
        rows.append(f'frames={n} presents={1 if mode=="continuous" else n} matches={n if ok and copy else 0}')
    rows.extend(['done ns=1200000000 submitFenceNs p50=321 p95=654 max=987', 'end'])
    return '\n'.join('GoShared '+s+' ' for s in rows)


class Check(unittest.TestCase):
    def test_progress(self):
        self.assertEqual(probe(launch())['presentCalls'], 1)
        self.assertEqual(probe(launch('demand'))['presentCalls'], 72)
        self.assertEqual(probe(launch())['readbackMatches'], 72)
        self.assertIsNone(probe(launch(copy=0))['readbackMatches'])
        self.assertEqual(probe(launch(ok=False))['readbackMatches'], 0)

    def test_invalid(self):
        for data in (launch()+launch(), launch().replace('presents=1', 'presents=2'),
                     launch()[:-4], launch().replace('acquired', 'failure line=34 result=-4')):
            with self.assertRaises(ValueError):
                probe(data)

    def test_history(self):
        result = layer(history('12 21 12\n12 31 12\n') + history('12 31 12\n12 41 12\n42 51 43\n'))
        self.assertEqual(result['displayRecords'], 4)
        self.assertEqual(result['distinctDesiredReady'], 2)
        self.assertEqual(result['longestSameStampRun'], 3)
        self.assertEqual(result['sameStampMedianIntervalNs'], 10)

    def test_bad_history(self):
        s = history('12 21 12\n')
        for bad in (s.replace('SurfaceView', 'Bounds'), s+history('12 21 18\n'),
                    s+history('12 26 12\n'), s+s.replace('#77','#78'), s[:-3]):
            with self.assertRaises(ValueError):
                layer(bad)


if __name__ == '__main__':
    unittest.main()
