# SPDX-License-Identifier: Apache-2.0
import unittest
from report import ROOT, expected, parse


class Logs(unittest.TestCase):
    def setUp(self):
        self.cases = ['#beginTestCaseResult '+ROOT+name+'\n<Result StatusCode="'+status+
                      '">test</Result>\n#endTestCaseResult\n' for name, status in expected()]
        self.end = 'END_QPA\n'

    def test_complete(self):
        rows = parse(''.join(self.cases)+self.end)
        self.assertEqual(len(rows), 63)
        self.assertEqual(list(rows.values()).count('Pass'), 20)

    def test_missing_or_duplicate(self):
        for s in ('', ''.join(self.cases), ''.join(self.cases[1:])+self.end,
                  self.cases[0]+''.join(self.cases)+self.end):
            with self.assertRaises(ValueError):
                parse(s)

    def test_no_partial_credit(self):
        rows = parse(''.join(self.cases).replace('"Pass"', '"Fail"', 1)+self.end)
        self.assertNotEqual(rows, dict(expected()))
