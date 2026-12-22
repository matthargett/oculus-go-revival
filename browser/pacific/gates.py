#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check selected Chromium 162 Android gate inputs in a Pacific graphics report.
This screen cannot decide if a given binary, driver or WebXR session will work.
"""
import argparse
import json
from pathlib import Path

BASE = (
    'robustBufferAccess',
    'shaderUniformBufferArrayDynamicIndexing',
    'shaderStorageBufferArrayDynamicIndexing',
    'shaderSampledImageArrayDynamicIndexing',
    'shaderStorageImageArrayDynamicIndexing',
    'fragmentStoresAndAtomics',
    'fullDrawIndexUint32',
)
CORE = ('depthBiasClamp', 'imageCubeArray', 'independentBlend', 'sampleRateShading')


def version(tag):
    major, minor, patch = map(int, tag.split('.'))
    return major, minor, patch


# Pinned Dawn physical-device checks for Qualcomm Vulkan 1.1. The columns
# are the compatibility and core minima, before any driver-specific tiers.
FLOORS = {
    'maxImageDimension1D': (4096, 8192), 'maxImageDimension2D': (4096, 8192),
    'maxImageDimensionCube': (4096, 8192), 'maxFramebufferWidth': (4096, 8192),
    'maxFramebufferHeight': (4096, 8192), 'maxImageDimension3D': (2048, 2048),
    'maxImageArrayLayers': (256, 256), 'maxBoundDescriptorSets': (4, 4),
    'maxDescriptorSetUniformBuffersDynamic': (8, 8),
    'maxDescriptorSetStorageBuffersDynamic': (4, 4),
    'maxPerStageDescriptorSampledImages': (16, 16),
    'maxPerStageDescriptorSamplers': (16, 16),
    'maxPerStageDescriptorStorageBuffers': (8, 8),
    'maxPerStageDescriptorStorageImages': (4, 4),
    'maxPerStageDescriptorUniformBuffers': (12, 12),
    'maxStorageBufferRange': (128 << 20, 128 << 20),
    'maxColorAttachments': (4, 8), 'maxUniformBufferRange': (16384, 65536),
    'maxVertexInputBindings': (8, 8), 'maxVertexInputAttributes': (16, 16),
    'maxVertexInputBindingStride': (2048, 2048), 'maxVertexInputAttributeOffset': (2047, 2047),
    'maxVertexOutputComponents': (68, 72), 'maxFragmentInputComponents': (68, 72),
    'maxComputeSharedMemorySize': (16384, 16384), 'maxComputeWorkGroupInvocations': (128, 256),
}


def check_limits(dev, missing, core):
    lim = dev['limits']

    def floor(name, n, compat_min, core_min):
        if n < compat_min:
            missing.append(name)
        elif n < core_min:
            core.append(name)

    for name, (compat_min, core_min) in FLOORS.items():
        floor(name, lim[name], compat_min, core_min)
    for name in ('minUniformBufferOffsetAlignment', 'minStorageBufferOffsetAlignment'):
        if lim[name] > 256:
            missing.append(name)
    for name in ('framebufferColorSampleCounts', 'framebufferDepthSampleCounts'):
        if lim[name] & 5 != 5:  # 1x and 4x
            missing.append(name)
    w, h = lim['maxViewportDimensions']
    floor('maxViewportDimensions', min(w, h), 4096, 8192)
    floor('viewportBoundsRange', lim['viewportBoundsRange'][1], 4096, 8192)
    x, y, z = lim['maxComputeWorkGroupSize']
    floor('maxComputeWorkGroupSize.xy', min(x, y), 128, 256)
    floor('maxComputeWorkGroupSize.z', z, 64, 64)
    x, y, z = lim['maxComputeWorkGroupCount']
    floor('maxComputeWorkGroupCount', min(x, y, z), 65535, 65535)
    # Maintenance4 devices would need a separate maxBufferSize property.
    if version(dev['apiVersion']) >= (1, 3, 0) or 'VK_KHR_maintenance4' in dev['extensions']:
        raise ValueError('this screen requires a Vulkan 1.1/1.2 device without maintenance4')
    floor('maxMemoryAllocationSize', dev['properties11']['maxMemoryAllocationSize'],
          256 << 20, 256 << 20)


def screen(vulkan, android_api):
    results = []
    for dev in vulkan['devices']:
        features = dev['features']
        core = [key for key in CORE if features[key] is not True]
        missing = [key for key in BASE if features[key] is not True]
        if not (features['textureCompressionBC'] is True or
                (features['textureCompressionETC2'] is True and
                 features['textureCompressionASTC_LDR'] is True)):
            missing.append('BC or both ETC2 and ASTC LDR')
        if version(vulkan['loaderVersion']) < (1, 1, 0):
            missing.append('Vulkan 1.1 loader')
        if version(dev['apiVersion']) < (1, 1, 0):
            missing.append('Vulkan 1.1 device')
        if dev['vendorID'] != 0x5143:
            raise ValueError('this screen covers only Qualcomm Android Vulkan')
        if android_api < 31:
            missing.append('Chromium Qualcomm Vulkan API 31 floor')
        if dev['deviceType'] == 4:
            missing.append('CPU adapter')
        if version(dev['apiVersion']) >= (1, 1, 0):
            check_limits(dev, missing, core)
        extensions = dev['extensions']
        if 'VK_ANDROID_external_memory_android_hardware_buffer' not in extensions:
            missing.append('Android hardware buffer extension')
        ahb = dev.get('rgbaHardwareBufferTest', {})
        queried = (ahb.get('function') is True and ahb.get('allocate') == 0 and ahb.get('createDevice') == 0 and
                   ahb.get('properties') == 0 and ahb.get('memoryTypeBits', 0) != 0)
        results.append(dict(device=dev['deviceName'], api=dev['apiVersion'],
                            missingSelectedGates=missing, missingCoreOnly=core,
                            hardwareBufferPropertiesQueried=queried))
    if not results:
        raise ValueError('no Vulkan device')
    return results


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path)
    parser.add_argument('--android-api', required=True, type=int)
    args = parser.parse_args()
    print(json.dumps(screen(json.loads(args.report.read_text())['vulkan'], args.android_api), indent=2))
