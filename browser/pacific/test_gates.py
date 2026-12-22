# SPDX-License-Identifier: BSD-3-Clause
import unittest

import gates


class Screen(unittest.TestCase):
    def setUp(self):
        self.features = {k: True for k in gates.BASE + gates.CORE}
        self.features.update(textureCompressionBC=False, textureCompressionETC2=True,
                             textureCompressionASTC_LDR=True)
        self.limits = {k: v[1] for k, v in gates.FLOORS.items()}
        self.limits.update(minUniformBufferOffsetAlignment=256, minStorageBufferOffsetAlignment=256,
                           framebufferColorSampleCounts=5, framebufferDepthSampleCounts=5,
                           maxViewportDimensions=[8192, 8192], viewportBoundsRange=[-8192, 8192],
                           maxComputeWorkGroupSize=[256, 256, 64],
                           maxComputeWorkGroupCount=[65535, 65535, 65535])
        self.device = dict(apiVersion='1.1.87', vendorID=0x5143, deviceName='synthetic', deviceType=1,
                           features=self.features, limits=self.limits,
                           extensions={'VK_ANDROID_external_memory_android_hardware_buffer': 2},
                           properties11={'maxMemoryAllocationSize': 256 << 20})
        self.vk = {'devices': [self.device], 'loaderVersion': '1.3.0'}

    def result(self, android=34):
        return gates.screen(self.vk, android)[0]

    def test_static_screen_does_not_infer_hardware_buffer_success(self):
        self.assertEqual(self.result()['missingSelectedGates'], [])
        self.assertEqual(self.result()['missingCoreOnly'], [])
        self.assertFalse(self.result()['hardwareBufferPropertiesQueried'])
        self.device['rgbaHardwareBufferTest'] = dict(function=True, allocate=0, createDevice=0,
                                                     properties=0, memoryTypeBits=8)
        self.assertTrue(self.result()['hardwareBufferPropertiesQueried'])
        self.device['rgbaHardwareBufferTest']['properties'] = -1
        self.assertFalse(self.result()['hardwareBufferPropertiesQueried'])

    def test_mobile_compression_or_bc(self):
        self.features['textureCompressionETC2'] = False
        self.assertIn('BC or both ETC2 and ASTC LDR', self.result()['missingSelectedGates'])
        self.features['textureCompressionBC'] = True
        self.assertEqual(self.result()['missingSelectedGates'], [])

    def test_core_only(self):
        self.features['independentBlend'] = False
        self.limits['maxFragmentInputComponents'] = 68
        self.limits['maxColorAttachments'] = 4
        self.assertCountEqual(self.result()['missingCoreOnly'],
                              ['independentBlend', 'maxColorAttachments', 'maxFragmentInputComponents'])
        self.assertEqual(self.result()['missingSelectedGates'], [])

    def test_shared_constraints(self):
        self.features['robustBufferAccess'] = False
        self.device['extensions'] = {}
        self.limits['minUniformBufferOffsetAlignment'] = 512
        self.limits['framebufferDepthSampleCounts'] = 3
        self.limits['maxComputeWorkGroupSize'][2] = 32
        self.assertCountEqual(self.result()['missingSelectedGates'], [
            'robustBufferAccess', 'minUniformBufferOffsetAlignment',
            'framebufferDepthSampleCounts', 'maxComputeWorkGroupSize.z',
            'Android hardware buffer extension'])

    def test_floor_versions_and_unsupported_input(self):
        self.vk['loaderVersion'] = '1.0.99'
        self.device['apiVersion'] = '1.0.99'
        self.assertCountEqual(self.result(30)['missingSelectedGates'], [
            'Vulkan 1.1 loader', 'Vulkan 1.1 device', 'Chromium Qualcomm Vulkan API 31 floor'])
        self.device['vendorID'] = 0
        with self.assertRaises(ValueError):
            self.result()
        self.vk['devices'] = []
        with self.assertRaises(ValueError):
            self.result()


if __name__ == '__main__':
    unittest.main()
