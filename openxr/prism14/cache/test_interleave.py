# SPDX-License-Identifier: GPL-3.0-only
"""Host checks for queue order in the generated Vulkan producer."""
from pathlib import Path
import unittest
import interleave
import resolve
import scene


base=Path(__file__).resolve().parents[2]/'scene'
app=(base/'prism.cpp').read_text()
raw=(base/'vulkan.cpp').read_text()
guarded=scene.apply('vulkan.cpp',raw,spare=True,check='1')


class Interleave(unittest.TestCase):
    def ordered(self,body,*keys):
        pos=[body.index(k) for k in keys]
        self.assertEqual(pos,sorted(pos))

    def test_submission_lifetime(self):
        for source in (guarded,resolve.apply('vulkan.cpp',guarded,'both')):
            for mode in ('yield','control','profile','profile-control'):
                client,vk=interleave.apply(app,source,mode)
                self.ordered(client,'xrCreateSession(', 'bindWarpYield(instance,session);',
                             'xrAcquireSwapchainImage(', 'draw(f,indices)', 'xrReleaseSwapchainImage(')
                self.assertEqual(vk.count('vkAllocateCommandBuffers('),2)
                self.assertIn('if (i==1) {',vk)
                self.ordered(vk,'static bool record(', 'vkEndCommandBuffer(cmd)',
                             'cmd=vk.tail[slot]', 'pass(i?vk.bounce:vk.scene,',
                             'pass(vk.resolve,vk.eyes[i][indices[i]]')
                test,draw=vk.split('static bool verifyStereo() {')[1].split('bool draw(')
                self.assertNotIn('vk.yield',test)
                self.assertNotIn('vk.eyes',test)
                self.assertEqual(test.count('vkQueueSubmit('),2)
                self.ordered(test,'&submit,VK_NULL_HANDLE', '&vk.tail[0]', '&submit,fence',
                             'vkWaitForFences(', 'vk.readback.data', 'vkResetCommandBuffer(vk.tail[0]',
                             'vk.readback.destroy(')
                draw=draw.split('void shutdownImages()')[0]
                self.assertNotIn('WaitIdle',draw)
                self.assertEqual(draw.count('vkQueueSubmit('),2)
                self.assertEqual(draw.count('vkWaitForFences('),1)
                self.ordered(draw,'vkWaitForFences(', 'vk.right[slot]!=indices[1]',
                             'vk.uniforms.write(', 'vkResetFences(', '&submit,VK_NULL_HANDLE',
                             'vk.yield(vk.session)', '&vk.tail[slot]', '&submit,*fence',
                             'if (result==XR_SUCCESS)', 'vk.yield=nullptr')
                self.assertEqual('result=true?XR_ERROR_FUNCTION_UNSUPPORTED' in vk,mode.endswith('control'))

    def test_profile_controls(self):
        for mode in ('yield','control','profile','profile-control','profile-base'):
            _,vk=interleave.apply(app,guarded,mode)
            if not mode.startswith('profile'):
                self.assertNotIn('measure::timer',vk)
                continue
            self.assertEqual(vk.count('measure::timer.stamp('),4)
            self.ordered(vk,*(f'timer.stamp(cmd,slot,{i})' for i in range(4)))
            self.ordered(vk,'vkWaitForFences(d,1,fence,', 'timer.collect(', 'record(cmd,slot,indices)')
            self.assertEqual(vk.count('vkQueueSubmit('),2 if mode=='profile-base' else 4)

    def test_reject_unverified_replay(self):
        for src in (raw,scene.apply('vulkan.cpp',raw,spare=True),
                    scene.apply('vulkan.cpp',raw,subpasses=True,check='1'),
                    guarded+'XR_RESOLVE_DIFF',guarded.replace('vkQueueSubmit','changed')):
            with self.assertRaises(ValueError):
                interleave.apply(app,src,'yield')
        with self.assertRaises(ValueError):
            interleave.apply(app,guarded,'unknown')


if __name__=='__main__':
    unittest.main()
