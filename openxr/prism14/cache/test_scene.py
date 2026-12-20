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

    def test_subpass_replay(self):
        shader=scene.apply('shaders.py',(base/'shaders.py').read_text(),subpasses=True)
        self.assertIn("expr=expr.replace('viewID','int(gl_ViewIndex)')",shader)
        self.assertIn("if multi:\n            header +=",shader)
        self.assertIn("if gl and multi:\n            eye =",shader)
        self.assertIn("if gl and multi:\n            vertex +=",shader)
        self.assertIn('layout(std140,set=1,binding=0)',shader)
        self.assertNotIn('int(opts.w)',shader)
        vk=scene.apply('vulkan.cpp',(base/'vulkan.cpp').read_text(),subpasses=True)
        for token in ('VkRenderPassMultiviewCreateInfo', 'masks[]={1,2}',
                      'views.pViewMasks=masks', 'rp.subpassCount=2',
                      'ci.subpass=1', 'vkDestroyPipeline(d,pipeline->right',
                      '3*slot+uint32_t(eye+1)', '3*slot+1+eye,constants'):
            self.assertIn(token,vk)
        self.assertNotIn('vk.layers',vk)
        self.assertNotIn('ONE_TIME_SUBMIT',vk)
        self.assertEqual(vk.count('vkCmdNextSubpass('),1)
        second=vk[vk.index('vkCmdNextSubpass('):vk.index('vkCmdEndRenderPass(')]
        self.assertIn('GRAPHICS,p.right',second)
        self.assertIn('vk.CmdBindDescriptorSets(',second)
        self.assertIn('vk.uniforms.bind(cmd,vk.layout,3*slot)',second)
        self.assertIn('vk.CmdDraw(',second)
        order=['vkWaitForFences(', 'if(!record(', 'vk.uniforms.write(3*slot,f)',
               'vk.uniforms.write(3*slot+1+eye,constants)', 'vkResetFences(', 'vkQueueSubmit(']
        positions=[vk.index(s) for s in order]
        self.assertEqual(positions,sorted(positions))

    def test_spare_layer(self):
        source=(base/'vulkan.cpp').read_text()
        with self.assertRaises(ValueError):
            scene.apply('vulkan.cpp',source,subpasses=True,spare=True)
        vk=scene.apply('vulkan.cpp',source,spare=True)
        for token in ('uint32_t mask=7;', 'maxMultiviewViewCount<3',
                      'maxImageArrayLayers<3', 'image.maxArrayLayers<3',
                      'im.arrayLayers=3;', 'VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,3',
                      'read.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,1,2}',
                      'vk.sampler,vk.sampled[i]', 'vkDestroyImageView(d,vk.sampled[i]',
                      'XR_SPARE pair_bytes=', '3*slot+1+eye,constants'):
            self.assertIn(token,vk)
        self.assertNotIn('vkCmdNextSubpass(',vk)
        self.assertEqual(vk.count('vk.CmdDraw('),1)
        shader=scene.apply('shaders.py',(base/'shaders.py').read_text(),spare=True)
        self.assertIn('(int(gl_ViewIndex)>>1)',shader)
        self.assertIn("if gl and multi:\n            eye =",shader)
        self.assertIn("if gl and multi:\n            vertex +=",shader)
        self.assertIn('if(gl_ViewIndex==0)gl_Position=vec4(0.,0.,2.,1.)',shader)

    def test_mrt_probe(self):
        source=(base/'vulkan.cpp').read_text()
        with self.assertRaises(ValueError):
            scene.apply('vulkan.cpp',source,probe='single')
        with self.assertRaises(ValueError):
            scene.apply('vulkan.cpp',source,True,probe='typo')
        self.assertNotIn('mrt::',scene.apply('vulkan.cpp',source,True))
        for mode in ('single','paired'):
            vk=scene.apply('vulkan.cpp',source,True,probe=mode)
            self.assertEqual('vkCmdNextSubpass(' in vk,mode=='paired')
            self.assertEqual('diagnostic replay mask=3' in vk,mode=='single')
            order=['mrt::mappings(true)', 'if(!record(', 'mrt::mappings(false)',
                   'mrt::inspect(false)', 'vkQueueSubmit(', 'vkWaitForFences(',
                   'mrt::inspect(true)']
            start=vk.index('mrt::mappings(true)')
            positions=[vk.index(s,start) for s in order]
            self.assertEqual(positions,sorted(positions))

    def test_resolve_reuse_after_unseen_pair(self):
        source=(base/'vulkan.cpp').read_text()
        for args in ({},{'subpasses':True},{'spare':True},
                     {'spare':True,'check':'1'}, {'subpasses':True,'check':'negative'}):
            vk=scene.apply('vulkan.cpp',source,**args)
            order=['out.image=image;', 'if (indices) {', 'VkImageMemoryBarrier output[2]',
                   'b.image=vk.eyes[i][indices[i]].image;',
                   'b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;',
                   'b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;',
                   '0,nullptr,2,output);', 'pass(vk.resolve,', 'vkEndCommandBuffer(']
            positions=[vk.index(t) for t in order]
            self.assertEqual(positions,sorted(positions))

    def test_corrupt_source(self):
        for name in ('shaders.py','vulkan.cpp'):
            with self.assertRaises(ValueError):
                scene.apply(name,'unexpected source')


if __name__ == '__main__':
    unittest.main()
