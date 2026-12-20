# SPDX-License-Identifier: GPL-3.0-only
"""Host checks for the paired multisample producer."""
from pathlib import Path
import unittest

import msaa
import scene

base = Path(__file__).resolve().parents[2]/'scene'
original = (base/'vulkan.cpp').read_text()
paired = scene.apply('vulkan.cpp',original,subpasses=True)


class Samples(unittest.TestCase):
    def test_only_sample_count_changes(self):
        baseline = msaa.msaa(paired,'1','0')
        for n in ('2','4'):
            generated = msaa.msaa(paired,n,'0')
            self.assertEqual(generated, baseline.replace(
                'samplesPerPixel=VK_SAMPLE_COUNT_1_BIT',
                f'samplesPerPixel=VK_SAMPLE_COUNT_{n}_BIT'))

    def test_incompatible_builds(self):
        for n,rate in (('8','0'),('1','1'),('2','2')):
            with self.assertRaises(ValueError):
                msaa.msaa(paired,n,rate)
        for code in (original,scene.apply('vulkan.cpp',original),
                     scene.apply('vulkan.cpp',original,spare=True)):
            with self.assertRaises(ValueError):
                msaa.msaa(code,'2','0')

    def test_image_support_before_device_creation(self):
        code = msaa.msaa(paired,'2','1')
        order=['vkGetPhysicalDeviceImageFormatProperties','query(transientUsage,tmp)',
               'framebufferColorSampleCounts','(available&samplesPerPixel)',
               'supported.features.sampleRateShading','if (!valid)',
               'enabled.sampleRateShading=VK_TRUE','XR(CreateVulkanDeviceKHR(']
        positions=[code.index(t) for t in order]
        self.assertEqual(positions,sorted(positions))

    def test_single_shared_scratch(self):
        code = msaa.msaa(paired,'4','0')
        for t in ('if (!i && useMSAA)', 'im.samples=samplesPerPixel',
                  'sub.pResolveAttachments=&resolve', 'VkSubpassDescription pair[]={sub,sub}',
                  'samples.rasterizationSamples=multi?samplesPerPixel:VK_SAMPLE_COUNT_1_BIT',
                  'const uint32_t masks[]={1,2}', 'recycle.image=vk.scratch',
                  'recycle.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT',
                  'vkDestroyImageView(d,vk.scratchView', 'vkDestroyImage(d,vk.scratch',
                  'vkFreeMemory(d,vk.scratchMemory'):
            self.assertEqual(code.count(t),1,t)
        self.assertLess(code.index('sub.pResolveAttachments'),code.index('pair[]={sub,sub}'))
        self.assertLess(code.index('recycle.image'),code.index('pass(i?vk.bounce'))
        self.assertLess(code.index('release(vk.stereo[i])'),code.index('vkDestroyImageView(d,vk.scratchView'))

    def test_sample_qualified_inputs(self):
        shader = scene.apply('shaders.py',(base/'shaders.py').read_text(),subpasses=True)
        generated = msaa.sample_inputs(shader)
        self.assertEqual(generated.count('sample in vec2 uv;'),1)
        self.assertIn("if multi and not gl:\n            frag=frag.replace(",generated)
        with self.assertRaises(ValueError):
            msaa.sample_inputs('invalid')


if __name__=='__main__':
    unittest.main()
