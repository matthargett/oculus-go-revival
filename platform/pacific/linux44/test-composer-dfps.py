#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the RAM guest CLI without invoking any builder or opening any device."""
from pathlib import Path
import runpy
import unittest
from unittest.mock import patch


def parse(*extra):
    script = Path(__file__).with_name("lineage_lab.py")
    args = [str(script), "out", "cc", "backup", "donor", "key", "dest", *extra]
    with patch("sys.argv", args), patch("probe.build") as build, patch("os.umask"):
        runpy.run_path(str(script), run_name="__main__")
        build.assert_called_once()
        return build.call_args.args[-1].args


class ComposerControls(unittest.TestCase):
    services = ("--framework", "services", "--health", "--kgsl", "kgsl",
                "--allocator", "allocator", "--zygote", "--suspend-service", "suspend")
    activities = ("--activities", "--software-audio", "--ram-vold", "vold")

    def test_opt_in(self):
        profile = (*self.services, *self.activities, "--composer")
        self.assertFalse(parse().composer_dfps)
        self.assertFalse(parse(*profile).composer_dfps)
        self.assertTrue(parse(*profile, "--composer-dfps").composer_dfps)

    def test_no_other_owner(self):
        for extra in [(), ("--composer",), ("--framework", "services", *self.activities)]:
            with self.subTest(extra=extra), self.assertRaisesRegex(ValueError, "--composer-dfps requires"):
                parse(*extra, "--composer-dfps")
        with self.assertRaisesRegex(ValueError, "single framebuffer owner"):
            parse(*self.services, *self.activities, "--panel", "--composer", "--composer-dfps")


if __name__ == "__main__":
    unittest.main()
