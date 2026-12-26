#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Host checks for the series list. They need no Chromium checkout."""
import json
from pathlib import Path
import unittest

import apply_series

HERE = Path(__file__).resolve().parent


def changed(patch):
    return sorted(line for line in patch.read_text().splitlines()
                  if line[:1] in ('+', '-') and line[:3] not in ('+++', '---'))


class Series(unittest.TestCase):
    def test_entries(self):
        series = json.loads((HERE / 'series.json').read_text())
        names = [entry['name'] for entry in series['series']]
        self.assertEqual(len(names), len(set(names)))
        for entry in series['series']:
            self.assertIn(entry['tree'], series['pins'])
            self.assertEqual('patch' in entry, 'generated' not in entry)
            if 'patch' in entry:
                self.assertTrue((HERE / entry['patch']).is_file(), entry['patch'])

    def test_pins_match_sources(self):
        pins = json.loads((HERE / 'series.json').read_text())['pins']
        lock = json.loads((HERE.parent / 'monado-ahb-layout' / 'lock.json').read_text())
        self.assertEqual((pins['chromium'], pins['dawn']), (lock['c'], lock['d']))
        readme = (HERE.parent / 'view-instancing' / 'README.md').read_text()
        for value in pins['chromium'], pins['dawn'], pins['sample']:
            self.assertIn(value, readme)
        self.assertIn(pins['angle'], (HERE.parent / 'angle' / 'README.md').read_text())

    def test_documented_order(self):
        names = [e['name'] for e in apply_series.selected(set())]
        for early, late in (('view-instancing-dawn', 'adreno-clear'),
                            ('view-instancing-dawn', 'monado-ahb-layout-dawn'),
                            ('view-instancing-chromium', 'monado-ahb-layout-chromium'),
                            ('missing-image', 'monado-ahb-layout-blink'),
                            ('foreground', 'media-delivery')):
            self.assertLess(names.index(early), names.index(late))

    def test_combined_patch_keeps_every_change(self):
        original = HERE.parent / 'media-delivery' / 'immersive-delivery.patch'
        self.assertEqual(changed(original), changed(HERE / 'immersive-delivery-combined.patch'))

    def test_skip(self):
        names = [e['name'] for e in apply_series.selected({'adreno-clear', 'angle-multiview'})]
        self.assertNotIn('adreno-clear', names)
        with self.assertRaises(SystemExit):
            list(apply_series.selected({'foreground'}))
        with self.assertRaises(SystemExit):
            list(apply_series.selected({'nonsense'}))

    def test_touched(self):
        modified, created = apply_series.touched(HERE.parent / 'missing-image' / 'missing-image.patch')
        self.assertIn('third_party/blink/renderer/modules/xr/xr_session.cc', modified)
        self.assertEqual(
            created, {'third_party/blink/renderer/modules/xr/xr_layer_shared_image_manager_test.cc'})


if __name__ == '__main__':
    unittest.main()
