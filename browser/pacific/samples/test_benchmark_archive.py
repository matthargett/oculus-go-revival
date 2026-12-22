# SPDX-License-Identifier: BSD-3-Clause
from pathlib import Path
from tempfile import TemporaryDirectory
import hashlib
import os
import unittest
from zipfile import ZipFile
import benchmark_archive as archive


class BenchmarkArchiveTest(unittest.TestCase):
    def test_paths(self):
        for name in ("webgpu/input-selection-benchmark.html", "webgpu/vr-barebones.html",
                     "js/render/core/renderer-gpu.js", "media/gltf/cube-room/albedo.png"):
            self.assertTrue(archive.select(archive.ROOT + name))
        for name in ("media/video.mp4", "media/gltf/cube-room-old/file", "webgpu/"):
            self.assertFalse(archive.select(archive.ROOT + name))
        self.assertFalse(archive.select("other/probe.html"))

    def test_unpinned_and_in_place(self):
        with TemporaryDirectory() as directory:
            source = Path(directory) / "sample.zip"
            source.write_bytes(b"bad")
            dest = source.with_name("output.zip")
            for output in (source, dest):
                with self.assertRaises(ValueError):
                    archive.subset(source, output)
            self.assertFalse(dest.exists())
            self.assertEqual(source.read_bytes(), b"bad")

    @unittest.skipUnless(os.getenv("PACIFIC_SAMPLE_ARCHIVE"), "point to the pinned archive")
    def test_rebuild(self):
        src = Path(os.environ["PACIFIC_SAMPLE_ARCHIVE"])
        with TemporaryDirectory() as directory:
            dst = Path(directory) / "subset.zip"
            archive.subset(src, dst)
            self.assertEqual(hashlib.sha256(dst.read_bytes()).hexdigest(), archive.OUTPUT)
            with ZipFile(src) as full, ZipFile(dst) as subset:
                names = sorted(filter(archive.select, full.namelist()))
                self.assertEqual(subset.namelist(), names)
                for name in names:
                    self.assertEqual(subset.read(name), full.read(name), name)
            with self.assertRaises(FileExistsError):
                archive.subset(src, dst)
