# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import runpy
import sys
from unittest import TestCase
from unittest.mock import patch

import probe


class TestDisplayNice(TestCase):
    def parse(self, *flags):
        lab = Path(__file__).with_name('lineage_lab.py')
        argv = [str(lab), 'out', 'cc', 'backup', 'donor', 'pubkey', 'dest', *flags]
        with patch.object(sys, 'argv', argv), patch.object(os, 'umask'), patch.object(probe, 'build') as build:
            runpy.run_path(str(lab), run_name='__main__')
            build.assert_called_once()
            return build.call_args[0][-1].args

    def test_default_off(self):
        self.assertFalse(self.parse().display_nice)

    def test_requires_activity_composer(self):
        for flags in ([], ['--composer']):
            with self.assertRaisesRegex(ValueError, '--display-nice requires --activities and --composer'):
                self.parse('--display-nice', *flags)

    def test_activity_profile(self):
        args = self.parse('--display-nice', '--framework', 'services', '--kgsl', 'gpu',
                          '--allocator', 'allocator', '--suspend-service', 'suspend',
                          '--zygote', '--composer', '--health', '--software-audio',
                          '--ram-vold', 'vold', '--activities')
        self.assertTrue(args.display_nice)
        self.assertFalse(args.display_rtprio)
