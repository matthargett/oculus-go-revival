# SPDX-License-Identifier: BSD-3-Clause
"""Generate real Dawn wire types and check descriptor lifetimes without a GPU."""
import os
from pathlib import Path
import subprocess
import sys


def section(text, start, end):
    if text.count(start) != 1:
        raise ValueError(start)
    i = text.index(start)
    return text[i:text.index(end, i)]


def check(base, dawn):
    generated = base / 'generated'
    generator = dawn / 'generator'
    # VERSION controls cache metadata only. Sparse trees need not carry .git.
    version = base / 'VERSION'
    version.write_text('08ce7086e35ffafb3058289d36752e6a2882fb54')
    common = ['--template-dir', generator / 'templates', '--output-dir', generated]
    for script, args in [
        ('dawn_version_generator.py', ['gen', '--dawn-dir', dawn, '--version-file',
                                       version, '--version-json',
                                       dawn / 'src/dawn/dawn_version.json']),
        ('dawn_json_generator.py', ['--dawn-json', base / 'dawn/src/dawn/dawn.json',
                                    '--targets', 'headers,cpp_headers'])]:
        subprocess.run([sys.executable, '-B', generator / script, *args, *common], check=True)

    api = base / 'chromium/third_party/blink/renderer/modules/webgpu'
    header = section((api / 'gpu_supported_limits.h').read_text(),
                     'struct ComboLimits :', '  explicit GPUSupportedLimits')
    body = section((api / 'gpu_supported_limits.cc').read_text(),
                   'GPUSupportedLimits::ComboLimits::ComboLimits()', '}  // namespace blink')
    utils = (base / 'dawn/src/dawn/native/vulkan/UtilsVulkan.cpp').read_text()
    mask = section(utils, 'uint32_t ViewMaskForViewCount(', '\nconstexpr char')
    pipeline = section((api / 'gpu_render_pipeline.cc').read_text(),
                       '  if (webgpu_desc->viewCount() != 1)', '  // Label')
    native = (base / 'dawn/src/dawn/native/Limits.cpp').read_text()
    predicate = section(native, '!supportedFeatures.IsEnabled(wgpu::FeatureName::ViewInstancing)', ',')
    source = (Path(__file__).with_name('header-test.cc')).read_text()
    for key, value in [('COMBO_HEADER', header), ('COMBO_BODY', body),
                       ('VIEW_MASK', mask), ('PIPELINE', pipeline), ('LIMIT_TEST', predicate)]:
        source = source.replace('/*' + key + '*/', value)
    for part, name, f in [('PASS', 'RenderPass', 'gpu_command_encoder.cc'),
                          ('BUNDLE', 'RenderBundleEncoder', 'gpu_render_bundle_encoder.cc')]:
        code = section((api / f).read_text(), f'  wgpu::{name}DescriptorViewCount views;',
                       f'  GPU{name}Encoder*' if part == 'PASS' else f'  GPU{name}*')
        source = source.replace('/*' + part + '*/', code)
    cpp = base / 'check.cc'
    cpp.write_text(source)
    exe = base / 'check'
    args = [os.environ.get('CXX', 'c++'), '-std=c++20', '-I', generated / 'include',
            '-I', dawn / 'include', cpp]
    subprocess.run([*args, '-fsyntax-only', '-DREAL_DESCRIPTORS'], check=True)
    subprocess.run([*args, '-o', exe], check=True)
    subprocess.run([exe], check=True)
    print('Generated wire declarations, descriptor chains, limits and Vulkan masks passed')
