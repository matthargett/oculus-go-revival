# SPDX-License-Identifier: BSD-3-Clause
"""Negative and positive staging checks with no network or checkout mutation."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import prepare


class TestStage(unittest.TestCase):
    def test_review_digest(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / '347117.patch').write_bytes(b'changed upstream')
            with self.assertRaisesRegex(ValueError, '347117'):
                next(prepare.reviews(root))

    def test_changed_source(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            f = root / 'js/render/core/renderer-gpu.js'
            f.parent.mkdir(parents=True)
            f.write_text('changed sample')
            with self.assertRaisesRegex(ValueError, 'unexpected source'):
                prepare.stage('sample', root, root / 'temp')
            self.assertEqual(f.read_text(), 'changed sample')

    def test_output_integrity(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            f = root / 'example'
            f.write_bytes(b'base\n')
            (root / 'example.patch').write_text(
                '--- a/example\n+++ b/example\n@@ -1 +1 @@\n-base\n+result\n')
            hashes = [prepare.digest(f.read_bytes()), prepare.digest(b'wrong\n')]
            with patch.object(prepare, 'HERE', root), patch.dict(
                    prepare.TREES, {'example': {'example': hashes}}):
                with self.assertRaisesRegex(ValueError, 'rebase mismatch'):
                    prepare.stage('example', root, root / 'tmp')
                hashes[1] = prepare.digest(b'result\n')
                diff = prepare.stage('example', root, root / 'copy')
                self.assertIn(b'+result', diff)
                self.assertEqual(f.read_bytes(), b'base\n')
