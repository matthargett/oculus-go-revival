# SPDX-License-Identifier: MIT
import json
import unittest
from test_timing import event, row
from test_audit import block
from webgpu_minute import compare, read_sample, rates


def fixture():
    w = dict(frames=380, ms=10000, wallMs=10000, fps=38, wallFps=38)
    return dict(variant="diagnostic-lod-benchmark-1-bundle-original-two-combined-60s",
                packed=dict(target=[1280, 1440, 2], timing=dict(peak=2)), ripple=True, msaa=True,
                checks=dict(ok=True, minute=True),
                minute=dict(complete=True, ordered=True, windows=[dict(w) for i in range(6)],
                            total=dict(w, frames=2280, ms=60000, wallMs=60000)))


class TestMinute(unittest.TestCase):
    def test_rates(self):
        d = fixture()
        self.assertTrue(rates(d)["all37"])
        d["minute"]["windows"][1].update(wallMs=11000, wallFps=380/11)
        d["minute"]["total"].update(wallMs=61000, wallFps=2280/61)
        self.assertFalse(rates(d)["all37"])
        d["minute"]["total"].update(frames=2281)
        with self.assertRaises(ValueError):
            rates(d)

    def test_no_credit_for_cancel_or_unmatched_session(self):
        d = fixture()
        d["checks"]["ok"] = False
        result = compare(d, "", "", 1)
        self.assertFalse(result["complete"])
        self.assertFalse(result["all37"])
        self.assertNotIn("display", result)
        with self.assertRaises(ValueError):
            compare(fixture(), "PacificM window 1\n"+row(event(1, 1)), "", 1)

    def test_explicit_input(self):
        prefix = "00:00:00 control-only webgpu/input-selection-benchmark.html "
        line = prefix + json.dumps(fixture())
        self.assertEqual(read_sample(line), fixture())
        with self.assertRaises(ValueError):
            read_sample(line+"\n"+line)
        with self.assertRaises(ValueError):
            read_sample(prefix + json.dumps(dict(fixture(), msaa=False)))

    def test_depth(self):
        d = fixture()
        d["packed"]["timing"]["peak"] = 3
        with self.assertRaises(ValueError):
            rates(d)
        d["variant"] = d["variant"].replace("two-", "three-grid70-alu3-")
        self.assertEqual(rates(d)["queue"], dict(limit=3, peak=3))
        for peak in (0, 4, None, True, 2.5):
            d["packed"]["timing"]["peak"] = peak
            with self.assertRaises(ValueError):
                rates(d)

    def test_single_sample_requires_explicit_opt_in_and_evidence(self):
        prefix = "00:00:00 control-only webgpu/input-selection-benchmark.html "
        d = fixture()
        d["variant"] = d["variant"].replace("-combined-", "-grid45-alu3-balanced-aa1-combined-")
        for samples in (4, 1):
            with self.assertRaises(ValueError):
                read_sample(prefix + json.dumps(d), samples)
        d["msaa"] = False
        with self.assertRaises(ValueError):
            read_sample(prefix + json.dumps(d))
        self.assertEqual(rates(read_sample(prefix + json.dumps(d), 1))["samples"], 1)
        del d["msaa"]
        with self.assertRaises(ValueError):
            read_sample(prefix + json.dumps(d), 1)

    def test_source_age_and_coverage(self):
        a, b, c, d = [event(i, i) for i in (1, 4400, 4401, 4402)]
        d = d._replace(source=c.source)
        result = compare(fixture(), "PacificM window 1\n"+"".join(map(row, (a, b, c, d))), block(b, c, d), 1)
        self.assertEqual(result["end_ns"], c.pose)
        self.assertEqual(result["display"]["paired"], 1)
        self.assertLess(result["display"]["span_s"], 0.02)
        self.assertEqual(result["warps"], 2)
