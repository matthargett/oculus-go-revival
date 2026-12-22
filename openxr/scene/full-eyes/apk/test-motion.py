#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the two-eye readback exchange with a local synthetic frame."""
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

ROOT=Path(__file__).resolve().parent


class Exchange(unittest.TestCase):
    def test_exchange(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/"exchange"
            subprocess.run(["c++","-std=c++17","-O2","-I",ROOT.parent,
                            ROOT/"motion-test.cpp","-o",exe], check=True)
            for mode in ["gles","dawn-gles","vulkan"]:
                with self.subTest(mode=mode):
                    ppm=Path(tmp)/(mode+"-0.ppm")
                    cmd=[exe,tmp,mode]+(["reverse"] if mode!="vulkan" else [])
                    task=subprocess.Popen(cmd)
                    try:
                        for _ in range(500):
                            if ppm.is_file() or task.poll() is not None:
                                break
                            time.sleep(.01)
                        img=ppm.read_bytes()
                        self.assertEqual(len(img),11059217)
                        self.assertEqual(img[:17],b"P6\n2560 1440\n255\n")
                        row=0 if mode=="vulkan" else (1439&255)
                        self.assertEqual(img[17:20],bytes([1,0,row]))
                        self.assertEqual(img[3857:3860],bytes([2,0,row]))
                        self.assertIsNone(task.poll())
                        ppm.with_suffix(".ok").touch()
                        self.assertEqual(task.wait(timeout=3),0)
                    finally:
                        if task.poll() is None:
                            task.kill()
                            task.wait()
                    self.assertEqual(subprocess.run(cmd).returncode,1)
                    ppm.unlink()
                    self.assertEqual(subprocess.run(cmd).returncode,1)


if __name__=="__main__":
    unittest.main()
