# SPDX-License-Identifier: GPL-3.0-only
import os
from pathlib import Path
import subprocess
import tempfile
from unittest import TestCase, main

from inject import instrument
from pressure import configure


class PacketProbe(TestCase):
    def test_scratch(self):
        scene = Path(__file__).resolve().parents[2] / 'scene'
        p, v = instrument((scene / 'prism.cpp').read_text(), (scene / 'vulkan.cpp').read_text())
        self.assertLess(p.index('glFinish();'), p.index('prism_packets::snapshot()'))
        self.assertLess(v.index('VK(vkQueueSubmit('), v.index('prism_packets::snapshot()'))
        with self.assertRaises(ValueError):
            instrument(p, v)
        with self.assertRaises(ValueError):
            instrument('', '', '2')
        p, v = instrument((scene / 'prism.cpp').read_text(), (scene / 'vulkan.cpp').read_text(), '1')
        for source in (p, v):
            self.assertIn('#define PRISM_CAPTURE_VSC 1', source)
        generated = configure((scene / 'shaders.py').read_text())
        self.assertIn('if not gl:', generated)
        compile(generated, 'shaders.py', 'exec')

    def test_exclusive_files(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d).resolve() / 'test'
            source = Path(__file__).with_suffix('.cpp')
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17',
                            source, '-o', exe], check=True)
            subprocess.run([exe, exe.parent], check=True)


if __name__ == '__main__':
    main()
