#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Apply to scratch files, check the resulting bytes, and run extracted C++ paths."""
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def section(text, start, end):
    if text.count(start) != 1:
        raise ValueError(start)
    i = text.index(start)
    return text[i:text.index(end, i)]


def main():
    src = Path(sys.argv[1])
    pins = json.loads((HERE / 'pins.json').read_text())
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        for name, (before, _) in pins.items():
            if before is None:
                if (src / name).exists():
                    raise FileExistsError(name)
                continue
            data = (src / name).read_bytes()
            if sha256(data).hexdigest() != before:
                raise ValueError(f'unexpected input {name}')
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            (tree / name).write_bytes(data)
        subprocess.run(['patch', '-s', '-f', '-p1', '-i', HERE / 'missing-image.patch'],
                       cwd=tree, check=True)
        for name, (_, after) in pins.items():
            if sha256((tree / name).read_bytes()).hexdigest() != after:
                raise ValueError(f'patch mismatch {name}')
        xr = tree / 'third_party/blink/renderer/modules/xr'
        text = (HERE / 'host.cc').read_text()
        for target, filename, start, end in [
            ('IMAGES', 'xr_layer_shared_image_manager', 'void XRLayerSharedImageManager::Reset()',
             '}  // namespace blink'),
            ('TEST', 'xr_layer_shared_image_manager_test', 'TEST(XRLayerSharedImageManagerTest,',
             '}  // namespace'),
            ('FRAME', 'xr_session', '    const bool webgpu_mailboxes =', '    // Dispatch the "redraw"'),
            ('MAILBOX', 'xr_gpu_swap_chain', '  const XRSharedImageData& content_image_data',
             '  scoped_refptr<WebGPUMailboxTexture>'),
            ('ARRAY', 'xr_gpu_texture_array_swap_chain', 'void XRGPUTextureArraySwapChain::OnFrameEnd()',
             '// Copy the texture layers'),
        ]:
            code = section((xr / (filename + '.cc')).read_text(), start, end)
            text = text.replace('/*' + target + '*/', code)
        (tree / 'host.cc').write_text(text)
        subprocess.run([os.getenv('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                        'host.cc', '-o', 'test'], cwd=tree, check=True)
        subprocess.run([tree / 'test'], check=True)
        print('PASS. Checked six Chromium paths, layer lookup, dispatch, retry, late loss and copy paths.')


if __name__ == '__main__':
    main()
