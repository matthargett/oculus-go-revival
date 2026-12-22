# SPDX-License-Identifier: GPL-3.0-only
import struct
import unittest
from verify import panel, log_report


def fixture(check):
    rows = ["enumerated=66 version=1 check=" + str(check),
            "active=2560x1440 slots=3 format=35907 producer=vulkan",
            "negative=6 passed", "gpu=sample api=401057 sync_fd=3"]
    for i in range(3):
        rows.append(f"slot={i} id={100+i} texture={1+i} size=2560x1440 layers=1 format=1 usage=0x300")
        rows.append("import format=37 features=80 types=1 bytes=14745600")
    if check:
        for i in range(26):
            rows.append(f"aliased frame={i} slot={i%3} marker={i//12%2} left=00ffff right=ffff00")
    rows += ["window=123,10000000123 intervals=60 fps=6.000 check=" + str(check),
             "vulkan reuses=77 stalled=1 already_signaled=0",
             f"closed frames=80 verified={80*check} fences=160"]
    return "".join("DirectAHB " + row + "\n" for row in rows)


class Verify(unittest.TestCase):
    def test_both_paths(self):
        for check in (0, 1):
            data = fixture(check)
            self.assertEqual(log_report(data, "vk", check)["reuse_stalls"], 1)
            with self.assertRaises(ValueError):
                log_report(data, "gl", check)
            with self.assertRaises(ValueError):
                log_report(data, "vk", 1-check)

    def test_bad_evidence(self):
        for before, after in (("fences=160", "fences=158"), ("usage=0x300", "usage=0x4300"),
                              ("id=102", "id=101"), ("verified=80", "verified=79"),
                              ("marker=1", "marker=0"), ("reuses=77", "reuses=76"),
                              ("format=37", "format=43"), ("features=80", "features=40"),
                              ("fps=6", "fps=7"), ("frame=0", "frame=9"),
                              ("negative=6 passed", "negative=5 passed")):
            with self.subTest(before=before), self.assertRaises(ValueError):
                log_report(fixture(1).replace(before, after), "vk", 1)

    def test_panel(self):
        data = bytearray(16+2560*1440*4)
        struct.pack_into("<4I", data, 0, 2560, 1440, 1, 1)
        for eye in (0, 1):
            for y in range(1440):
                rgba = bytes((eye*255, 255, (1-eye)*255, 255))
                if 375 <= y < 415 or eye and 285 <= y < 320:
                    rgba = bytes((0, 0, 0, 255))
                if 980 <= y < 1090:
                    rgba = bytes((0, eye*255, 255, 255))
                offset = 16 + 4*(2560*y+eye*1280)
                data[offset:offset+5120] = rgba*1280
        self.assertEqual(panel(data), {"panel_marker": 0, "panel_probes": 54})
        for y in (305, 395, 720, 1032):
            offset = 16 + 4*(2560*y+1920)
            old = data[offset:offset+4]
            data[offset:offset+4] = bytes((255, 0, 0, 255)) if y != 1032 else bytes((255,255,0,255))
            with self.subTest(y=y), self.assertRaises(ValueError):
                panel(data)
            data[offset:offset+4] = old
        with self.assertRaises(ValueError):
            panel(data[:-1])


if __name__ == "__main__":
    unittest.main()
