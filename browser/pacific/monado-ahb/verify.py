#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check an unpatched M162 source tree and exercise extracted C++ methods."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def section(text, start, end):
    lo = text.index(start)
    hi = text.index(end, lo)
    return text[lo:hi]


def run(src, headers, ndk, out):
    lock = json.loads((HERE / 'lock.json').read_text())
    for name, digest in lock['files'].items():
        path = src / name
        if digest is None:
            if path.exists():
                raise ValueError(f'Already patched: {path}')
            continue
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'Wrong source revision: {path}')
        (out / name).parent.mkdir(parents=True, exist_ok=True)
        (out / name).write_bytes(data)
    subprocess.run(['patch', '-f', '-p1', '-i', HERE / 'chromium.patch'],
                   cwd=out, check=True)
    root = out / 'device/vr/openxr'
    cc = (root / 'android/openxr_graphics_binding_open_gles.cc').read_text()
    old = (root / 'openxr_swapchain_info.cc').read_text()
    cls = 'OpenXrGraphicsBindingOpenGLES::'
    body = (HERE / 'lifecycle-test.cc').read_text()
    pieces = {
        'RETIRE': section((root / 'openxr_graphics_binding.h').read_text(),
                          '  bool MustRetireRuntimeBuffers(', '  void SetProducerFenceSupport('),
        'SUBMISSION': section((root / 'openxr_render_loop.cc').read_text(),
                              'bool OpenXrRenderLoop::CheckRuntimeSubmission(', '#endif'),
        'MISSING': section((root / 'openxr_render_loop.cc').read_text(),
                           '  if (graphics_binding_ && graphics_binding_->HasExposedRuntimeBuffer() &&',
                           '#endif'),
        'VISIBILITY': section((root / 'openxr_render_loop.cc').read_text(),
                              '  if (is_presenting_ && graphics_binding_->MustRetireRuntimeBuffers(',
                              '#endif'),
        'INITIALIZE': section(cc, 'bool InitializeRuntimeImage(', '}  // namespace'),
        'CLEAR': section(old, 'void OpenXrSwapchainInfo::Clear()', '}  // namespace'),
        'RENDER': section(cc, '  if (swap_chain_info->uses_runtime_buffer) {',
                          '  const gfx::Size swapchain_image_size ='),
        'WAIT': section(cc, 'bool '+cls+'WaitOnFence(', 'bool '+cls+'ShouldFlipSubmittedImage('),
        'IMPORT': section(cc, 'bool '+cls+'CanUseRuntimeBuffer(', 'void '+cls+'OnSwapchainImageReady('),
        'READY': section(cc, 'void '+cls+'OnSwapchainImageReady(', 'bool '+cls+'SetOverlayTexture('),
    }
    for key, method in pieces.items():
        body = body.replace('/* '+key+' */', method)
    cpp = out / 'verify.cc'
    cpp.write_text(body)
    path = out / 'third_party/openxr/src/include'
    path.mkdir(parents=True)
    (path / 'openxr').symlink_to(headers.resolve(), target_is_directory=True)
    # Use the real NDK descriptor, usage flags, XR function calling convention
    # and arm64 ABI. Only the host run needs minimal Android declarations.
    compiler = next((ndk / 'toolchains/llvm/prebuilt').glob('*/bin/aarch64-linux-android29-clang++'))
    flags = ['-std=c++20', '-Werror', '-Wall', '-I', out, cpp]
    subprocess.run([compiler, *flags, '-fsyntax-only'], check=True)
    fake = out / 'host/android'
    fake.mkdir(parents=True)
    (fake / 'hardware_buffer.h').write_text("""
#include <stdint.h>
struct AHardwareBuffer;
struct AHardwareBuffer_Desc { uint32_t width, height, layers, format; uint64_t usage; };
enum { AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM = 1,
       AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE = 256,
       AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT = 512,
       AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT = 16384 };
""")
    exe = out / 'test'
    subprocess.run([os.environ.get('CXX', 'c++'), *flags, '-I', out / 'host',
                    '-o', exe], check=True)
    subprocess.run([exe], check=True)
    print('Passed pinned patch, arm64 syntax and mocked ownership/fence checks')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('src', type=Path)
    ap.add_argument('--ndk', type=Path, required=True)
    ap.add_argument('--headers', type=Path, help='Directory containing openxr.h')
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        run(args.src, args.headers or args.src / 'third_party/openxr/src/include/openxr',
            args.ndk, Path(tmp))
