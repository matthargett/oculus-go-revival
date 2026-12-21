# SPDX-License-Identifier: BSD-3-Clause
import unittest
from matrix import inventory, page_result, results, summary


class MatrixTest(unittest.TestCase):
    def test_missing_and_retries(self):
        row = '10:20:30.100 result vr.html {"sessions":[],"activations":0}\n'
        report = list(inventory(["vr.html", "other.html"], [("trace", row * 2)]))
        self.assertEqual(report[0], report[1])
        self.assertEqual(report[0][2], "no-activation-or-vr-request")
        self.assertEqual(report[2][2], "no-result")
        self.assertIn("1/2", report[3][0])

    def test_inline_does_not_establish_immersive(self):
        s = {"mode":"inline", "status":"started", "completed":60}
        self.assertEqual(summary("vr.html", {"sessions":[s], "activations":1}), "no-immersive-vr-request")
        self.assertEqual(summary("inline-stereo.html", {"sessions":[s]}), "inline-callback")

    def test_reject_distinct_from_no_callbacks(self):
        s = {"mode":"immersive-vr", "status":"rejected", "error":"NotSupportedError: failure"}
        self.assertEqual(summary("vr.html", {"sessions":[s]}), "rejected-NotSupportedError")
        s["status"] = "ended"
        self.assertEqual(summary("vr.html", {"sessions":[s]}), "immersive-vr-no-completed-callback")

    def test_layers_and_benchmark_distinct_from_callbacks(self):
        report = {"sessions":[{"mode":"immersive-vr", "status":"started", "completed":61, "stereo":61, "maxLayers":2}]}
        self.assertEqual(summary("webgpu/quad-layer.html",report), "stereo-pose-and-multiple-layers")
        self.assertEqual(page_result("webgpu/quad-layer.html",report), "no redraw confirmation")
        self.assertEqual(page_result("webgpu/input-selection-benchmark.html",report), "no benchmark result")


    def test_legacy_control_and_polyfill_are_scoped_to_one_page(self):
        log = """10:20:30.101 start layers-samples/media-layer-sample.html
10:20:30.102 console Injected Layers Polyfill
10:20:30.103 button {"ready":false,"label":"DEMUXER_ERROR_NO_SUPPORTED_STREAMS"}
10:20:30.104 result layers-samples/media-layer-sample.html {"sessions":[],"activations":0}
10:20:30.105 start other.html
10:20:30.106 result other.html {"sessions":[],"activations":0}
10:20:30.107 ERROR cutoff.html RAM deadline"""
        attempts = list(results(log))
        self.assertEqual(len(attempts), 2)
        self.assertEqual(summary(*attempts[0]), "media-no-supported-streams")
        self.assertTrue(attempts[0][1]["polyfill"])
        self.assertNotIn("polyfill", attempts[1][1])
        self.assertNotIn("button", attempts[1][1])

    def test_preflight_gates(self):
        report = {"sessions": [], "button": {"ready": False, "status": "Multiview Unsupported"}}
        self.assertEqual(summary("layers-samples/proj-multiview.html", report), "sample-multiview-gate")
        report["button"] = {"ready": False}
        self.assertEqual(summary("vr.html", report), "control-unavailable")
        report["mediaBinding"] = False
        self.assertEqual(summary("webgpu/media-layer-sample.html", report), "media-binding-unavailable")
        self.assertEqual(summary("vr.html", {}), "no-observer")

    def test_tracking_retry_and_cutoff(self):
        inline = {"mode":"inline", "status":"rejected", "required":["inline-stereo"]}
        report = {"sessions":[inline], "variant":"tracking"}
        self.assertEqual(summary("inline-stereo.html", report), "no-inline-request")
        report["sessions"].append(dict(inline, required=["local"], status="started", completed=3))
        self.assertEqual(summary("inline-stereo.html", report), "inline-callback")
        report["cutoff"] = True
        self.assertEqual(summary("inline-stereo.html", report), "cutoff")

    def test_do_not_combine_separate_sessions_or_stale_page_results(self):
        first = {"mode":"immersive-vr", "status":"ended", "completed":8, "stereo":8}
        second = {"mode":"immersive-vr", "status":"started", "completed":0, "maxLayers":2}
        page = "webgpu/quad-layer.html"
        report = {"sessions":[first, second], "text":"Pass: Quad layer rendered and needsRedraw cleared."}
        self.assertEqual(summary(page, report), "immersive-vr-no-completed-callback")
        self.assertEqual(page_result(page, report), "no redraw confirmation")
        second["completed"] = 1
        self.assertEqual(summary(page, report), "vr-callback-no-stereo-pose")
        self.assertEqual(page_result(page, report), "sample reports redraw cleared")
        report["errors"] = ["Exception"]
        self.assertEqual(summary(page, report), "callback-with-errors")
        self.assertEqual(page_result(page, report), "no redraw confirmation")

    def test_keep_negative_results_and_failed_start_distinct(self):
        s = {"mode":"immersive-vr", "status":"ended", "completed":8, "stereo":8}
        text = "Benchmark result: fewer than 2 shapes held 85.5 fps."
        report = {"sessions":[s], "text": text}
        bench = "webgpu/input-selection-benchmark.html"
        self.assertEqual(page_result(bench, report), text)
        report["text"] = "Benchmark failed to start: invalid."
        self.assertEqual(page_result(bench, report), "benchmark failed or cancelled")
        report["text"] = "Destroy test complete: 3 passed, 2 failed."
        self.assertEqual(page_result("layers-samples/destroy-layer.html", report), report["text"])

    def test_compatibility_runs_do_not_count_as_native_layers(self):
        page = "webgpu/quad-layer.html"
        s = {"mode":"immersive-vr", "status":"started", "completed":17, "stereo":17, "maxLayers":1}
        report = {"sessions":[s], "compatibility":{"submitted":17, "errors":[]}}
        self.assertEqual(summary(page, report), "projection-compat-stereo-pose")
        report["compatibility"]["errors"].append("validation")
        self.assertEqual(summary(page, report), "projection-compat-errors")
        report["text"] = "Pass: Quad layer rendered and needsRedraw cleared."
        self.assertEqual(page_result(page, report), "no redraw confirmation")

    def test_reject_malformed_or_unlisted_results(self):
        for text in ("[]", '{"sessions":null}', "bad"):
            with self.assertRaises(ValueError):
                list(results("10:20:30.100 result bare.html " + text))
        with self.assertRaises(ValueError):
            list(inventory(["vr.html"], [("trace", "10:20:30.100 result other.html {}")]))


if __name__ == "__main__":
    unittest.main()
