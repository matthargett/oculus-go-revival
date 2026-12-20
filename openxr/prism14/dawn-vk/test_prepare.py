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

    def test_pre_encode(self):
        src = (Path(__file__).resolve().parents[2] / 'scene' / 'prism.cpp').read_text()
        for mode in ('1', 'verify'):
            baseline = prepare(src, mode)
            self.assertEqual(prepare(src, mode, '0'), baseline)
            self.assertNotIn('encodeFrame(', baseline)
            early = prepare(src, mode, '1')
            self.assertEqual(early.count('encodeFrame('), 1)
            self.assertEqual(early.count('xrEndFrame('), 2)
            self.assertNotIn('draw(f,pair.index)', early)
            markers = ['EyePair pair(eyes);', 'auto commands=encodeFrame();',
                       'if (!commands) return false;', 'if (!pair.next()) return false;',
                       '!drawEncoded(f,pair.index,std::move(commands)) || !pair.release()']
            positions = [early.index(m) for m in markers]
            self.assertEqual(positions, sorted(positions))
            with self.assertRaises(ValueError):
                prepare(src, mode, '2')


if __name__ == '__main__':
    main()
