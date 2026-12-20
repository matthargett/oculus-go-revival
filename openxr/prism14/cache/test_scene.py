# SPDX-License-Identifier: GPL-3.0-only
"""Check the private replay variants without an Android device."""
from pathlib import Path
import unittest
import scene

here = Path(__file__).resolve().parent
src = here.parent
base = src.parent / 'scene'


class Replay(unittest.TestCase):
    def test_immutable_source_and_uniform_layout(self):
        shader = (base/'shaders.py').read_text()
        generated = scene.apply('shaders.py',shader)
        self.assertEqual(generated.count('layout(std140,set=1,binding=0)'),1)
        self.assertNotIn('push_constant',generated)
        self.assertEqual(generated.count('if gl and multi:'),4)
        self.assertIn("expr=expr.replace('viewID','int(opts.w)')",generated)
        self.assertEqual(scene.apply('other',shader),shader)

    def test_producer_order(self):
        generated = scene.apply('vulkan.cpp',(base/'vulkan.cpp').read_text())
        self.assertNotIn('ONE_TIME_SUBMIT',generated)
        self.assertNotIn('VkRenderPassMultiviewCreateInfo',generated)
        self.assertIn('vk.layers[i][eye]',generated)
        self.assertIn('layer,1}',generated)
        self.assertIn('2*slot+uint32_t(eye)',generated)
        self.assertIn('2*slot+eye,constants',generated)
        self.assertIn('p.pipe==vk.resolve.pipe?1:0',generated)
        self.assertIn('p.pipe==vk.resolve.pipe?height:innerHeight',generated)
        self.assertIn('VK_IMAGE_VIEW_TYPE_2D_ARRAY',generated)
        self.assertIn('release(target)',generated)
        self.assertNotIn('vkCmdPushConstants',generated)
        self.assertIn('vk.right[slot]!=indices[1]',generated)
        order=['vkWaitForFences(', 'if(!record(', 'vk.uniforms.write(',
               'vkResetFences(', 'vkQueueSubmit(']
        places=[generated.index(s) for s in order]
        self.assertEqual(places,sorted(places))

    def test_corrupt_source(self):
        for name in ('shaders.py','vulkan.cpp'):
            with self.assertRaises(ValueError):
                scene.apply(name,'unexpected source')


if __name__ == '__main__':
    unittest.main()
