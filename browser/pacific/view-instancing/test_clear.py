#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Test the optional Adreno 530 workaround on the host with Android NDK headers."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from check_headers import section

HERE = Path(__file__).resolve().parent


def main():
    dawn = Path(sys.argv[1])
    inc, = (Path(os.environ['ANDROID_NDK_HOME']) / 'toolchains/llvm/prebuilt').glob(
        '*/sysroot/usr/include')
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for sub in ('vulkan', 'vk_video'):
            (root / sub).symlink_to(inc / sub)
        vk = root / 'src/dawn/native/vulkan'
        vk.mkdir(parents=True)
        for name in ('RenderPassCache.h', 'RenderPassCache.cpp', 'CommandBufferVk.cpp'):
            f = vk / name
            f.write_bytes((dawn / f.relative_to(root)).read_bytes())
        subprocess.run(['git', 'apply', HERE / 'adreno-clear.patch'], cwd=root, check=True)
        text = (HERE / 'clear-test.cc').read_text()
        for part, name, start, stop in [
            ('PLAN', 'RenderPassCache.h', 'struct ExplicitStereoClears {', '// Caches'),
            ('BUILD', 'RenderPassCache.cpp', 'template <class InfoType>\nvoid PlanStereoClears(',
             'template <class InfoType>\nvoid InitializePassInfo('),
            ('RECORD', 'CommandBufferVk.cpp', 'void RecordStereoClears(', 'VkIndexType VulkanIndexType('),
        ]:
            text = text.replace('/*' + part + '*/', section((vk / name).read_text(), start, stop))
        (root / 'check.cc').write_text(text)
        subprocess.run([os.getenv('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                        '-I', root, 'check.cc', '-o', 'check'], cwd=root, check=True)
        subprocess.run([root / 'check'], check=True)
        print('Vulkan 1 and 2 clear planning and recording tests passed')


if __name__ == '__main__':
    main()
