# SPDX-License-Identifier: Apache-2.0
from pathlib import Path
import tempfile
import unittest

from report import check
from shaders import build


def fixture():
    rows = ["begin", "sensors manager=1 accel=0 gyro=0", "gpu=Example samplers=16 sampled=128"]
    for n in (16, 32):
        for r in (0, 1):
            rows.append(f"layers={n} reverse={r} pixels=8192 bad_left=0 bad_right=0 max_error=0")
    return "".join(f"GoMonado {line} \n" for line in rows + ["finished pass=1"])


class Test(unittest.TestCase):
    def test_both_orders(self):
        result = check(fixture())
        self.assertEqual(result["pixels"], 32768)
        self.assertFalse(result["gyroscope"])

    def test_complete_run(self):
        good = fixture()
        for bad in (good + good, good[:180], good.replace("reverse=1", "reverse=0"),
                    good.replace("layers=16", "layers=32"), good.replace("bad_right=0", "bad_right=3"),
                    good.replace("max_error=0", "max_error=4"), good.replace("pass=1", "pass=0")):
            with self.assertRaises(ValueError):
                check(bad)

    def test_reject_unpinned_shader(self):
        with tempfile.TemporaryDirectory() as name:
            path = Path(name)
            (path / "layer_projection.vert").write_text("different shader")
            with self.assertRaises(ValueError):
                build(path, path, path)


if __name__ == "__main__":
    unittest.main()
