# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import runpy
import sys
from unittest import TestCase
from unittest.mock import patch

import probe


class TestFormatLists(TestCase):
    def parse(self, *flags):
        lab = Path(__file__).with_name('lineage_lab.py')
        argv = [str(lab), 'out', 'cc', 'backup', 'donor', 'pubkey', 'dest', *flags]
        with patch.object(sys, 'argv', argv), patch.object(os, 'umask'), patch.object(probe, 'build') as build:
            runpy.run_path(str(lab), run_name='__main__')
            build.assert_called_once()
            return build.call_args[0][-1].args

    def test_default_off(self):
        self.assertFalse(self.parse().format_lists)

    def test_needs_sdm(self):
        with self.assertRaisesRegex(ValueError, '--format-lists requires --sdm-extension'):
            self.parse('--format-lists')

    def test_activities(self):
        opts = self.parse('--framework', 'services', '--kgsl', 'gpu',
                          '--allocator', 'allocator', '--suspend-service', 'suspend',
                          '--zygote', '--composer', '--health', '--software-audio',
                          '--ram-vold', 'vold', '--activities', '--sdm-extension',
                          '--format-lists')
        self.assertTrue(opts.format_lists)
        self.assertFalse(opts.no_provoking_vertex)
        self.assertFalse(opts.bresenham_test)

    def test_bresenham_selection(self):
        with self.assertRaisesRegex(ValueError, '--bresenham-test needs --format-lists'):
            self.parse('--bresenham-test')
        flags = ['--framework', 'services', '--kgsl', 'gpu', '--allocator', 'allocator',
                 '--suspend-service', 'suspend', '--zygote', '--composer', '--health',
                 '--software-audio', '--ram-vold', 'vold', '--activities', '--sdm-extension',
                 '--format-lists', '--bresenham-test']
        self.assertTrue(self.parse(*flags).bresenham_test)
        self.assertTrue(self.parse(*flags, '--mapper-cube-probe').mapper_cube_probe)
        with self.assertRaisesRegex(ValueError, '--bresenham-test needs --format-lists'):
            self.parse(*flags, '--no-provoking-vertex')

    def test_provoking_opt_out(self):
        with self.assertRaisesRegex(ValueError, '--no-provoking-vertex requires --format-lists'):
            self.parse('--no-provoking-vertex')
        opts = self.parse('--framework', 'services', '--kgsl', 'gpu',
                          '--allocator', 'allocator', '--suspend-service', 'suspend',
                          '--zygote', '--composer', '--health', '--software-audio',
                          '--ram-vold', 'vold', '--activities', '--sdm-extension',
                          '--format-lists', '--no-provoking-vertex', '--mapper-cube-probe')
        self.assertTrue(opts.no_provoking_vertex)
        self.assertTrue(opts.mapper_cube_probe)

    def test_cube_requires_format_volume(self):
        self.assertFalse(self.parse().mapper_cube_probe)
        with self.assertRaisesRegex(ValueError, '--mapper-cube-probe requires --format-lists'):
            self.parse('--mapper-cube-probe')
