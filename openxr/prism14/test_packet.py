# SPDX-License-Identifier: GPL-3.0-only
import unittest
from history import read_history, SCAN
from packet import analyze
from test_history import rows


def fixture():
    log,timeline = rows()
    frames = read_history(log)
    triples = [(f.id,f.sample,f.sample-1000000) for f in frames]
    triples.extend([(5,12*SCAN,0),(6,13*SCAN,0)])
    return log,timeline,triples


def run(log,timeline,triples):
    row = 'PacificXR XR_PACKET '+' '.join(str(x) for t in triples for x in t)
    return analyze(log+'\n'+row,timeline)


class PacketTest(unittest.TestCase):
    def test_join(self):
        result = run(*fixture())
        self.assertEqual(result['groups']['all']['tracked'],3)
        self.assertEqual(result['groups']['repeat']['displayed'],1)
        self.assertEqual(result['groups']['unclassified']['displayed'],2)
        self.assertEqual(result['groups']['all']['gyro_to_present_ms'],[42.711]*3)
        self.assertEqual(result['groups']['all']['sample_to_ready_ms'],[27.808]*3)
        self.assertEqual(result['missing_slots'],1)

    def test_held(self):
        log,timeline,t = fixture()
        t[1] = 2,t[1][1],0
        stats = run(log,timeline,t)['groups']['repeat']
        self.assertEqual(stats['held'],1)
        self.assertIsNone(stats['gyro_to_present_ms'])

    def test_reuse(self):
        log,timeline,t = fixture()
        t[1] = 2,t[1][1],t[0][2]
        self.assertEqual(run(log,timeline,t)['reused_gyro'],1)

    def test_bad_row(self):
        log,timeline,t = fixture()
        i,s,g = t[1]
        for bad in [(1,s,g),(i,s+1,g),(i,s,s+1),(i,s,-2),(i,s)]:
            with self.subTest(bad=bad),self.assertRaises(ValueError):
                run(log,timeline,t[:1]+[bad]+t[2:])

    def test_missing(self):
        with self.assertRaises(ValueError):
            analyze(*rows())
