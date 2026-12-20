# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
from unittest import TestCase, main
from runpy import run_path

from uniform import specialize


class Eye(TestCase):
    def test_fragments(self):
        base = Path(__file__).resolve().parents[1]
        original = (base.parent / 'scene/dawn/prism.wgsl').read_text()
        shadow = run_path(str(base / 'scaling/shadow.py'))['specialize']('prism.wgsl', original)
        detail = run_path(str(base / 'scaling/detail.py'))['apply']('prism.wgsl', shadow)
        lighting = run_path(str(base / 'scaling/lighting.py'))['specialize']('prism.wgsl', detail)
        for src in (original, shadow, detail, lighting):
            old = src.split('@fragment fn ')[1:]
            new = specialize(src)
            self.assertNotIn('instance_index', new)
            self.assertNotIn('v.eye', new)
            self.assertNotIn('@location(1)', new)
            for fragment, expected in zip(new.split('@fragment fn ')[1:], old):
                self.assertIn('u32(u.opts.w)', fragment)
                back = fragment.replace('    let selectedEye=u32(u.opts.w);\n', '')
                self.assertEqual(back.replace('selectedEye', 'v.eye'), expected)
            with self.assertRaises(ValueError):
                specialize(new)


if __name__ == '__main__':
    main()
