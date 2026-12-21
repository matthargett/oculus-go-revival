# SPDX-License-Identifier: GPL-2.0-only
"""Offline input checks for the opt-in display profiling guest."""
import os
import subprocess
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from hashlib import sha256

from lineage_lab import DISPLAY_PROFILES, display_profile


def guest(path, **changes):
    options = dict(activities=True, composer=True, zygote=True,
                   kgsl=Path('fw'), framework='services', profile_display=path)
    options.update(changes)
    return display_profile(SimpleNamespace(**options))


class Profile(unittest.TestCase):
    def test_default_and_dependencies(self):
        self.assertIsNone(display_profile(SimpleNamespace()))
        self.assertIsNone(guest(None))
        for key in ('activities', 'composer', 'zygote', 'kgsl', 'framework'):
            with self.assertRaisesRegex(ValueError, 'activities display lab'):
                guest(Path('unused'), **{key: False})

    def test_fifo_requires_profile(self):
        with self.assertRaisesRegex(ValueError, '--profile-sf-fifo requires --profile-display'):
            guest(None, profile_sf_fifo=True)
        with self.assertRaisesRegex(ValueError, 'ordinary display scheduling baseline'):
            guest(Path('unused'), profile_sf_fifo=True, display_rtprio=True)
        with self.assertRaisesRegex(ValueError, 'activities display lab'):
            guest(Path('unused'), profile_sf_fifo=True, activities=False)

    def test_fifo_policy(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder)/'fifo'
            source = Path(__file__).with_name('test_sf_fifo.c')
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            source, '-o', exe], check=True)
            subprocess.run([exe], check=True, capture_output=True)

    def test_pins(self):
        self.assertEqual(DISPLAY_PROFILES, {
            902216: 'e892b57f24c284a24c2f5fc414176a97711b0b013e63566d495817610cd57793',
            903400: '2b4ab9b0283a0c65aacf41f320a92ce8544717e01309c47df56c77c6d4ae0b4d',
        })
        with tempfile.TemporaryDirectory() as folder:
            helper = Path(folder).resolve()/'helper'
            for size in DISPLAY_PROFILES:
                helper.write_bytes(b'X'*size)
                with self.assertRaisesRegex(ValueError, 'digest'):
                    guest(helper)

    def test_input_replacement_and_links(self):
        payload = b'collector fixture'
        with tempfile.TemporaryDirectory() as folder, patch.dict(
                DISPLAY_PROFILES, {len(payload): sha256(payload).hexdigest()}, clear=True):
            root = Path(folder).resolve()
            (root/'bin').mkdir()
            helper = root/'bin'/'helper'
            helper.write_bytes(payload)
            checked = guest(helper)
            self.assertEqual(guest(helper, profile_sf_fifo=True), checked)
            helper.write_bytes(b'a'*len(payload))
            self.assertEqual(checked, payload)
            with self.assertRaisesRegex(ValueError, 'digest'):
                guest(helper)
            helper.write_bytes(payload)
            (root/'link').symlink_to(helper)
            (root/'parent').symlink_to(root/'bin', target_is_directory=True)
            os.mkfifo(root/'fifo')
            for path in (root/'link', root/'parent'/'helper', root/'fifo', root/'bin',
                         root/'bin'/'..'/'bin'/'helper'):
                with self.assertRaises((ValueError, OSError)):
                    guest(path)
            os.link(helper, root/'second')
            with self.assertRaisesRegex(ValueError, 'helper file'):
                guest(helper)


if __name__ == '__main__':
    unittest.main()
