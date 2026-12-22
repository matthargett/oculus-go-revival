# SPDX-License-Identifier: GPL-3.0-only
"""Host checks for the resolve experiment."""
from pathlib import Path
import math
import random
import unittest
import compare
import resolve
import scene

source=Path(__file__).resolve().parents[2]/'scene'


def floor(uv, eye, rot):
    x,y=uv
    d=(eye[0]+(eye[1]-eye[0])*x,eye[2]+(eye[3]-eye[2])*(1-y),-1)
    def cross(a,b):
        return [a[k-2]*b[k-1]-a[k-1]*b[k-2] for k in range(3)]
    c=cross(rot[:3],d)
    r=cross(rot[:3],c)
    return [d[i]+2*(rot[3]*c[i]+r[i]) for i in range(3)]


class Resolve(unittest.TestCase):
    def test_fullscreen_interpolation(self):
        rand=random.Random(530)
        for frame in range(10):
            eye=[rand.uniform(.4,1.7)*s for s in (-1,1,-1,1)]
            q=[rand.uniform(-1,1) for i in range(4)]
            norm=math.sqrt(sum(x*x for x in q))
            rot=[v/norm for v in q]
            vertex=[floor(uv,eye,rot) for uv in ((0,0),(2,0),(0,2))]
            for x,y in [(0,0),(1279,1439),(0,1439),(1279,0),
                        (rand.randrange(1280),rand.randrange(1440))]:
                u,v=(x+.5)/1280,(y+.5)/1440
                weights=[1-.5*(u+v),u*.5,v*.5]
                for k,actual in enumerate(floor((u,v),eye,rot)):
                    expected=sum(w*d[k] for w,d in zip(weights,vertex))
                    self.assertAlmostEqual(actual,expected,places=12)

    def test_modes(self):
        for spare in (True,False):
            args=dict(subpasses=not spare,spare=spare)
            shader=scene.apply('shaders.py',(source/'shaders.py').read_text(),**args)
            vk=scene.apply('vulkan.cpp',(source/'vulkan.cpp').read_text(),**args)
            for mode in ('ray','pixel','both'):
                frag=resolve.apply('shaders.py',shader,mode)
                cpp=resolve.apply('vulkan.cpp',vk,mode)
                self.assertIn("if not gl and stage=='resolve':",frag)
                self.assertEqual('gl_FragCoord.xy' in frag,mode!='ray')
                self.assertEqual('interpRay' in frag,mode!='pixel')
                self.assertEqual('BIT|VK_SHADER_STAGE_VERTEX_BIT' in cpp,mode!='pixel')
                self.assertIn('XR_EYEEFF mode='+mode,cpp)

    def test_hidden_full_eye_comparison(self):
        for spare in (False,True):
            args=dict(subpasses=not spare,spare=spare,check='1')
            initial=scene.apply('vulkan.cpp',(source/'vulkan.cpp').read_text(),**args)
            self.assertNotIn('XR_RESOLVE_DIFF',resolve.apply('vulkan.cpp',initial,'both'))
            vk=resolve.apply('vulkan.cpp',compare.apply(initial),'both')
            self.assertIn('return verifyStereo() && compareResolve();',vk)
            self.assertIn('if (!indices && vk.scratch)',vk)
            self.assertIn('pass(variant?vk.resolve:vk.reference,vk.scratchTarget,width,vk.comparisonEye)',vk)
            self.assertIn('copy.bufferOffset=VkDeviceSize(variant)*width*height*4;',vk)
            body=vk.split('static bool compareResolve() {')[1].split('bool draw(')[0]
            self.assertNotIn('vk.eyes',body)
            self.assertIn('if (width!=1280 || height!=1440)',body)
            order=['record(cmd,0,nullptr)', 'vkWaitForFences(', 'vk.readback.data',
                   'XR_RESOLVE_DIFF pose=', 'vkResetCommandBuffer(', 'vk.readback.destroy(',
                   'releaseComparison();','XR_RESOLVE_DIFF done']
            pos=[body.index(key) for key in order]
            self.assertEqual(pos,sorted(pos))

    def test_invalid_mode_and_source(self):
        for mode in ('ray','unknown'):
            with self.assertRaises(ValueError):
                resolve.apply('vulkan.cpp','invalid',mode)


if __name__=='__main__':
    unittest.main()
