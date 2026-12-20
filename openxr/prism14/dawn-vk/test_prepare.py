# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
from unittest import TestCase, main

from prepare import prepare


class Prepare(TestCase):
    def test_modes(self):
        src = (Path(__file__).resolve().parents[2] / 'scene' / 'prism.cpp').read_text()
        prod = prepare(src, '1')
        audit = prepare(src, 'verify')
        self.assertNotIn('TRANSFER_SRC', prod)
        self.assertEqual(audit.replace('|XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT', ''), prod)
        self.assertNotIn('xrReleaseSwapchainImage(', prod)
        self.assertIn('if (!pair.next()) return false;', prod)
        self.assertIn('!draw(f,pair.index) || !pair.release()', prod)
        self.assertEqual(prod.count('xrEndFrame('), 2)
        with self.assertRaises(ValueError):
            prepare(prod, 'verify')
        with self.assertRaises(ValueError):
            prepare(src, '0')


if __name__ == '__main__':
    main()
