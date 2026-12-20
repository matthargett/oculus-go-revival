# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the generated startup guard, including the alpha decision."""
from pathlib import Path
import shutil
import subprocess
import unittest

import scene

base = Path(__file__).resolve().parents[2] / 'scene'


class StereoTest(unittest.TestCase):
    def test_build_and_audit_default(self):
        # Source the shared build setup with placeholder dependency paths.
        root = Path(__file__).resolve().parents[1]
        env = {k: '/unused' for k in ('REPO', 'HYPERXR', 'JAVA_HOME', 'BUILD_TOOLS',
                                      'ANDROID_JAR', 'ANDROID_NDK_HOME', 'SHADER_TOOLS')}
        for spare, override, want in ((None, None, '-'), ('0', None, '-'),
                                      ('1', None, '1'), ('1', '0', '0'),
                                      ('1', '1', '1'), ('0', 'negative', 'negative'),
                                      ('1', 'bad', 'bad')):
            opts = env.copy()
            if spare is not None:
                opts['PACIFIC_VK_SPARE_REPLAY'] = spare
            if override is not None:
                opts['PACIFIC_VK_STEREO_TEST'] = override
            # A separate process must inherit the same value as the build.
            cmd = """set -eu; source ./common.sh
                /bin/bash -c 'echo "${PACIFIC_VK_STEREO_TEST--}"'"""
            value = subprocess.check_output(['/bin/bash', '-c', cmd], env=opts, cwd=root, text=True)
            self.assertEqual(value.strip(), want, (spare, override))

    source = (base / 'vulkan.cpp').read_text()
    shader = (base / 'shaders.py').read_text()

    def test_variants(self):
        for spare in (False, True):
            args = dict(subpasses=not spare, spare=spare)
            cpp = scene.apply('vulkan.cpp', self.source, **args, check='1')
            self.assertNotIn('XR_STEREO_TEST', scene.apply('vulkan.cpp', self.source, **args))
            self.assertEqual(scene.apply('shaders.py', self.shader, **args),
                             scene.apply('shaders.py', self.shader, **args, check='1'))
            self.assertIn('copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,%d,2}' % spare, cpp)
            self.assertIn('vk.valid[slot]=!vk.freshOnly', cpp)
            self.assertIn('if (!indices)', cpp)
            draw = cpp.split('bool draw(const Frame')[1].split('void shutdownImages()')[0]
            self.assertNotIn('CopyImageToBuffer', draw)
            self.assertNotIn('readback', draw)
            self.assertEqual(draw.count('vkQueueSubmit('), 1)
            probe = cpp.split('static bool verifyStereo() {')[1].split('bool draw(')[0]
            self.assertNotIn('vk.eyes', probe)
            self.assertLess(probe.index('vkWaitForFences'), probe.index('vk.readback.data'))
            self.assertIn('if (test!=1)', probe)
            self.assertLess(probe.index('vkResetCommandBuffer'), probe.index('vk.readback.destroy'))

    def test_negative_only_behind_guard(self):
        cpp = scene.apply('vulkan.cpp', self.source, subpasses=True, check='negative')
        self.assertIn('uint32_t mask=3;', cpp)
        self.assertIn('return verifyStereo();', cpp)
        self.assertIn('vk.freshOnly=true;', cpp)
        self.assertNotIn('vkCmdNextSubpass', cpp)
        for args in (dict(check='1'), dict(spare=True, check='negative'),
                     dict(subpasses=True, check='1', probe='single'),
                     dict(subpasses=True, check='typo')):
            with self.assertRaises(ValueError):
                scene.apply('vulkan.cpp', self.source, **args)

    @unittest.skipUnless(shutil.which('c++'), 'requires a C++17 compiler')
    def test_frozen_scene_or_bounce(self):
        # Compile the actual generated predicate with both eye orders, stale
        # data from each pass, a zeroed readback and an out-of-range floor.
        cpp = scene.apply('vulkan.cpp', self.source, spare=True, check='1')
        begin = cpp.index('int scene[]={p[3]')
        end = cpp.index('LOG("XR_STEREO_TEST n=', begin)
        body = cpp[begin:end]
        test = """
constexpr bool accepts(int sky,int sl,int sr,int bl,int br) {
    int p[]={0,0,0,sl,0,0,0,sr,0,0,0,bl,0,0,0,br};
""" + body + """
    return pass;
}
static_assert(accepts(0,255,34,0,255));
static_assert(accepts(1,34,255,255,0));
static_assert(!accepts(1,255,255,255,0));
static_assert(!accepts(1,34,34,255,0));
static_assert(!accepts(1,34,255,0,0));
static_assert(!accepts(1,34,255,255,255));
static_assert(!accepts(1,255,34,0,255));
static_assert(!accepts(0,0,0,0,0));
static_assert(!accepts(0,255,38,0,255));
"""
        subprocess.run(['c++', '-std=c++17', '-x', 'c++', '-fsyntax-only', '-'],
                       input=test, text=True, check=True)
